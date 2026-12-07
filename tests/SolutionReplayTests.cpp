// Recorded solutions: file format, recording, readable replay failures, and a
// replay of every recorded solution against the current rules and levels.

#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayRoute.hpp"
#include "engine/Level.hpp"
#include "engine/LevelCatalog.hpp"
#include "engine/LevelEditor.hpp"
#include "engine/Solution.hpp"
#include "engine/SolutionCoverage.hpp"
#include "engine/SolutionStore.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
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

const Level::Definition walkAndPushDefinition {
    .layers = {
        { "......", "......", "......" },
        { "C    E", "  R   ", "      " },
    },
};

const Level::Definition coverageWalkDefinition {
    .layers = { { "..." }, { "C E" } },
};

const Level::Definition circlingPadDefinition {
    .layers = {
        { "......", "\",....", "'`...." },
        { "Q E   ", "$     ", "      " },
    },
};

void testEngineerGemActionsAndInventorySurviveSolutionReplay()
{
    TEST("engineerGemActionsAndInventorySurviveSolutionReplay");
    const auto definition = Level::parseDefinition({
        "@character engineer",
        "@gem {\"cell\":[1,0,1]}", "@gem {\"cell\":[2,0,1]}",
        "@layer 0", ".......", "@layer 1", "CRR   E",
    }, "engineer solution");
    const auto level = Level::loadFromDefinition(definition, "engineer solution");
    const std::array inputs {
        PlayerInput::Right, PlayerInput::HandleGem, PlayerInput::Right, PlayerInput::HandleGem,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    const auto recording = solution::recordTimed(level, definition, timedMoves(inputs, 0.5f), "engineer solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    const auto parsed = solution::parse(solution::serialize(recording.solution));
    CHECK(parsed == recording.solution);
    CHECK(parsed.run.frames[1].input.handleGemPressed);
    CHECK(solution::replay(level, parsed).passed);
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
    Level::Definition definition {
        .layers = { { "......", "......" }, { "C R#  ", "     E" } },
        .character = CharacterType::Engineer,
    };
    definition.layers[1][0][1] = tileTypeToChar(TileType::PowerupForcePush);
    const Level level = Level::loadFromDefinition(definition, "force push solution");
    const std::vector<PlayerInput> inputs {
        PlayerInput::Right, PlayerInput::Interact, PlayerInput::Down,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    const auto recording = solution::recordTimed(level, definition, timedMoves(inputs, 0.5f), "force push solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.collectedPowerups ==
        std::vector<GridPosition3>({ { 1, 0, 1 } }));
    CHECK(recording.solution.run.finalState.players[0].abilities(level.character()).has(CharacterAbility::ForcePush));
    CHECK(recording.solution.run.finalState.movables[0].cell == GridPosition3({ 4, 0, 1 }));
    const auto text = solution::serialize(recording.solution);
    CHECK(text.find("collectedPowerups") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(level, parsed).passed);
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
    CHECK(!solution::replay(level, changed).passed);

    auto direct = definition;
    direct.layers[1][0][1] = ' ';
    CHECK(solution::levelDigest(direct) != solution::levelDigest(definition));
    auto covered = direct;
    covered.plates.push_back({ .cell = { 0, 0, 1 }, .tile = TileType::PowerupForcePush });
    CHECK(solution::levelDigest(covered) != solution::levelDigest(direct));
    CHECK(solution::levelDigest(Level::parseDefinition(Level::serializeDefinition(covered), "covered powerup digest")) ==
        solution::levelDigest(covered));
}

void testStateDigestTracksMechanicalStateAndController()
{
    TEST("stateDigestTracksMechanicalStateAndController");
    const auto level = Level::loadFromDefinition(walkAndPushDefinition, "state digest");
    const auto state = rules::initialState(level);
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

    solution::Solution recording {
        .levelDigest = solution::levelDigest(walkAndPushDefinition),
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
    const auto puzzle = Level::parseDefinition({
        "@ranger {\"cell\":[0,0,1]}",
        "@druid {\"cell\":[1,0,1]}",
        "@layer 0", ".....",
        "@layer 1", "CC E ",
    }, "druid solution");
    const auto puzzleLevel = Level::loadFromDefinition(puzzle, "druid solution");
    const std::array inputs {
        PlayerInput::CycleHero, PlayerInput::Left, PlayerInput::Left, PlayerInput::Undo,
        PlayerInput::Undo, PlayerInput::Left, PlayerInput::Right, PlayerInput::Right,
    };
    const auto frames = timedMoves(inputs, 0.5f);
    GameplaySession session;
    session.reset(puzzleLevel);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto advance = [&](const solution::TimedFrame& frame) {
        (void)GameplayLoop::update(puzzleLevel, session, presentation, frame.input, frame.elapsedSeconds, true);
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

    const auto recording = solution::recordTimed(puzzleLevel, puzzle, frames, "druid solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (recording.solved) {
        const auto parsed = solution::parse(solution::serialize(recording.solution));
        CHECK(parsed.run.finalState.movables.size() == 1);
        CHECK(parsed.run.finalState.movables.at(0).type == TileType::SkippingCrystal);
        const auto& origin = parsed.run.finalState.movables.at(0).crystalOrigin;
        CHECK(origin && origin->character == CharacterType::Ranger);
        CHECK(solution::replay(puzzleLevel, parsed).passed);
    }
}

void testRecordSerializeParse()
{
    TEST("timed solution control frames and final state round trip");
    const auto level = Level::loadFromDefinition(walkAndPushDefinition, "solution test");
    const std::array inputs {
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Down, PlayerInput::Up,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    auto frames = timedMoves(inputs);
    const auto recording = solution::recordTimed(level, walkAndPushDefinition, frames, "test level", nullptr, false);
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    const auto parsed = solution::parse(solution::serialize(recording.solution));
    CHECK(parsed == recording.solution);
    CHECK(parsed.run.frames == frames);
    CHECK(parsed.run.inputCount == inputs.size());
    CHECK(parsed.run.finalState.movables.at(0).cell == GridPosition3({ 2, 2, 1 }));
    CHECK(solution::replay(level, parsed).passed);

    frames.pop_back();
    CHECK(!solution::recordTimed(level, walkAndPushDefinition, frames, "incomplete").solved);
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
    Level::Definition definition { .layers = { { "..." }, { "C E" } } };
    const std::string levelFields = "@layer 0\n...\n@layer 1\nC E\n@water none";
    CHECK(solution::digestText(solution::levelDigest(definition)) ==
        gameplayRouteTextFingerprint(levelFields + "default"));
    definition.character = CharacterType::Thief;
    CHECK(solution::digestText(solution::levelDigest(definition)) ==
        gameplayRouteTextFingerprint(levelFields + "thief"));
    definition.character = CharacterType::Druid;
    CHECK(solution::digestText(solution::levelDigest(definition)) ==
        gameplayRouteTextFingerprint(levelFields + "druid"));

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
    const Level::Definition definition {
        .layers = {
            { "..." },
            { "C9E" },
        },
        .character = CharacterType::Lorekeeper,
    };
    const Level level = Level::loadFromDefinition(definition, "wardrobe solution");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(level, definition, timedMoves(inputs), "wardrobe solution");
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
    CHECK(solution::replay(level, parsed).passed);
}

void testLeverStateSurvivesSolutionRoundTrip()
{
    TEST("leverStateSurvivesSolutionRoundTrip");
    const Level::Definition definition {
        .layers = { { "...." }, { "Q GE" } },
        .gates = { { .cell = { 2, 0, 1 }, .pressurePlates = { { 0, 0, 1 } } } },
        .plates = { { { 0, 0, 1 }, TileType::LeverWest } },
    };
    const Level level = Level::loadFromDefinition(definition, "lever solution");
    const std::vector<PlayerInput> inputs { PlayerInput::Interact, PlayerInput::Interact,
        PlayerInput::Interact, PlayerInput::Right, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(level, definition, timedMoves(inputs, 0.5f), "lever solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.activeLevers.size() == 1);
    const std::string text = solution::serialize(recording.solution);
    CHECK(text.find("\"activeLevers\"") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(level, parsed).passed);
}

void testRedGateUnlockStateSurvivesSolutionRoundTrip()
{
    TEST("redGateUnlockStateSurvivesSolutionRoundTrip");
    Level::Definition definition {
        .layers = { { ".....", "....." }, { "     ", "QGE  " } },
        .gates = { { .cell = { 1, 1, 1 }, .color = { 1, 0, 0 } } },
    };
    definition.layers[1][0][0] = tileTypeToChar(TileType::BeamEmitterRedSouth);
    const auto level = Level::loadFromDefinition(definition, "red gate solution");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(level, definition, timedMoves(inputs, 0.5f), "red gate solution");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    if (!recording.solved) return;
    CHECK(recording.solution.run.finalState.unlockedGates == std::vector<GridPosition3>({ { 1, 1, 1 } }));
    const auto text = solution::serialize(recording.solution);
    CHECK(text.find("\"unlockedGates\"") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recording.solution);
    CHECK(solution::replay(level, parsed).passed);
}

void testDigestTracksGameplayContentOnly()
{
    TEST("digestTracksGameplayContentOnly");
    Level::Definition decorated = walkAndPushDefinition;
    decorated.decorations.push_back({ .model = "tree" });
    CHECK(solution::levelDigest(decorated) ==
        solution::levelDigest(walkAndPushDefinition));
    Level::Definition padded = walkAndPushDefinition;
    padded.layers[1][2] += "   ";
    CHECK(solution::levelDigest(padded) ==
        solution::levelDigest(walkAndPushDefinition));
    Level::Definition moved = walkAndPushDefinition;
    moved.layers[1][1] = "   R  ";
    CHECK(solution::levelDigest(moved) !=
        solution::levelDigest(walkAndPushDefinition));
    Level::Definition linked = walkAndPushDefinition;
    linked.objectLinks.push_back({
        .cell = { 2, 1, 1 },
        .color = { 0.2f, 0.4f, 1.0f },
    });
    CHECK(solution::levelDigest(linked) !=
        solution::levelDigest(walkAndPushDefinition));
    auto portal = walkAndPushDefinition;
    portal.portals.push_back(
        { .cell = { 2, 1, 1 }, .color = { 0.2f, 0.4f, 1 } });
    const auto portalDigest = solution::levelDigest(portal);
    auto lock = walkAndPushDefinition;
    lock.lockPlates.push_back({ .cell = { 2, 1, 1 } });
    const auto lockDigest = solution::levelDigest(lock);
    CHECK(lockDigest != solution::levelDigest(walkAndPushDefinition));
    lock.lockPlates[0].startEnabled = true;
    CHECK(solution::levelDigest(lock) != lockDigest);
    const auto enabledDigest = solution::levelDigest(lock);
    lock.lockPlates[0].pressurePlates.push_back({ 1, 1, 1 });
    CHECK(solution::levelDigest(lock) != enabledDigest);
    CHECK(portalDigest != solution::levelDigest(walkAndPushDefinition));
    portal.portals[0].color.x = 0.2001f;
    CHECK(solution::levelDigest(portal) == portalDigest);
    portal.portals[0].color.x = 1.0f;
    CHECK(solution::levelDigest(portal) != portalDigest);

    // Gates: only a start-open gate adds to the digest.
    auto gated = walkAndPushDefinition;
    gated.layers[1][2] = "G     ";
    gated.gates.push_back({ .cell = { 0, 2, 1 } });
    const auto gatedDigest = solution::levelDigest(gated);
    gated.gates[0].startOpen = true;
    CHECK(solution::levelDigest(gated) != gatedDigest);
}

void testCoveredButtonDigestSurvivesLevelRoundTrip()
{
    TEST("covered button digest survives level round trip");
    const auto definition = Level::parseDefinition({
        "@plate {\"cell\":[0,0,1],\"tile\":\"Button\"}",
        "@layer 0", "...", "@layer 1", "Q E",
    }, "covered button");
    const auto saved = Level::parseDefinition(Level::serializeDefinition(definition), "saved covered button");
    CHECK(solution::levelDigest(saved) == solution::levelDigest(definition));
}

void writeScreen(
    const std::filesystem::path& path, const Level::Definition& definition)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    for (const std::string& line : Level::serializeDefinition(definition)) {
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
    const Level level = Level::loadFromDefinition(coverageWalkDefinition, "coverage walk");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right };
    const auto recording =
        solution::recordTimed(level, coverageWalkDefinition, timedMoves(inputs), "coverage walk");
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
    LevelLocation location,
    const Level::Definition& definition,
    std::string_view reason)
{
    // Fixture reasons below contain no characters requiring JSON escaping.
    std::ostringstream text;
    text << "{\"format\":1,\"drafts\":[{\"level\":" << location.level
         << ",\"screen\":" << location.screen << ",\"level-digest\":\""
         << solution::digestText(solution::levelDigest(definition))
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
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    const auto screen = screenFilePath(levelDirectoryPath(levels, 0), 0);
    writeScreen(screen, circlingPadDefinition);
    LevelEditor editor;
    editor.initialize(levels, temp.path() / "runtime", 0, 0);
    const bool opened = editor.openDocument(screen);
    CHECK_MESSAGE(opened, editor.status().c_str());
    if (!opened) return;
    const auto playable = editor.beginDraftPlayback();
    CHECK_MESSAGE(playable.has_value(), editor.status().c_str());
    if (!playable) return;
    const Level& level = *playable;
    const auto definition = editor.documentDefinition();
    CHECK(solution::levelDigest(definition) == solution::levelDigest(circlingPadDefinition));
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right };

    constexpr std::size_t winningFrameCount = 18;
    std::vector<solution::TimedFrame> frames(winningFrameCount + 1);
    for (auto& frame : frames) {
        frame.elapsedSeconds = 1.0f / 32.0f;
    }
    frames[2].input.right.pressed = true;
    // The second press queues while the hero's first move and the pad's ride
    // are both in flight.
    frames[6].input.right.pressed = true;
    frames.back().input.left.pressed = true;

    GameplaySession session;
    session.reset(level);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    for (std::size_t frame = 0; frame < winningFrameCount; ++frame) {
        const auto update = GameplayLoop::update(level, session, presentation,
            frames[frame].input, frames[frame].elapsedSeconds, true);
        CHECK(update.draftSolved == (frame + 1 == winningFrameCount));
        if (frame == 6) {
            CHECK(session.inFlight().size() == 2);
        }
    }
    CHECK(session.state().players[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(session.state().movables[0].cell == GridPosition3({ 1, 1, 1 }));
    CHECK(session.inFlight().size() == 1);

    const auto recorded = solution::recordTimed(level, definition, frames, "screen0.scr (draft)");
    CHECK_MESSAGE(recorded.solved, recorded.error.c_str());
    CHECK(recorded.solution.run.inputCount == inputs.size());
    CHECK(recorded.solution.run.frames.size() == winningFrameCount);
    CHECK(recorded.solution.run.finalState == session.state());

    const std::string text = solution::serialize(recorded.solution);
    CHECK(text.find("format 6\n") != std::string::npos);
    const auto parsed = solution::parse(text);
    CHECK(parsed == recorded.solution);
    CHECK(solution::replay(level, parsed).passed);

    auto changed = parsed;
    changed.run.finalState.movables[0].cell = { 0, 1, 1 };
    const auto wrongState = solution::replay(level, changed);
    CHECK(!wrongState.passed);
    CHECK(wrongState.message.find("frame 18") != std::string::npos);
    changed = parsed;
    changed.run.frames[6].input.right.pressed = false;
    CHECK(!solution::replay(level, changed).passed);
    changed = parsed;
    ++changed.run.inputCount;
    CHECK(!solution::replay(level, changed).passed);

    const auto changes = solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr (draft)", definition, frames });
    CHECK(std::ranges::any_of(changes, [&](const auto& change) {
        return change.kind == solution::StoreChange::Kind::Saved && change.inputCount == inputs.size();
    }));
    const auto file = solutions / solution::fileNameFor({ 0, 0 });
    CHECK(std::filesystem::is_regular_file(file));
    if (!std::filesystem::is_regular_file(file)) return;
    const auto stored = solution::parse(readText(file));
    CHECK(stored.recordedFor == "level0/screen0");
    CHECK(stored.run == parsed.run);
    const auto coverage = solution::auditCoverage(levels, solutions);
    CHECK(coverage.passed());
    CHECK(coverage.screens == 1 && coverage.replayed == 1);

    auto draft = definition;
    draft.layers[0][0].back() = 'W';
    const auto draftLevel = Level::loadFromDefinition(draft, "edited circling lily pad");
    const auto draftDigest = solution::levelDigest(draft);
    CHECK(draftDigest != stored.levelDigest);
    CHECK(hasKind(solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr (draft)", draft, frames }),
        solution::StoreChange::Kind::Saved));
    const auto draftFile = solutions / "drafts" / (solution::digestText(draftDigest) + ".solution");
    CHECK(std::filesystem::is_regular_file(draftFile));
    if (!std::filesystem::is_regular_file(draftFile)) return;
    const std::string draftText = readText(draftFile);
    const auto draftProof = solution::parse(draftText);
    CHECK(solution::replay(draftLevel, draftProof).passed);
    CHECK(solution::parse(readText(file)) == stored);

    auto invalidDraft = draftProof;
    ++invalidDraft.run.inputCount;
    writeText(draftFile, solution::serialize(invalidDraft));
    writeScreen(screen, draft);
    CHECK(!hasKind(solution::reconcileStore(levels, solutions), solution::StoreChange::Kind::Moved));
    CHECK(solution::parse(readText(file)) == stored);
    CHECK(!solution::auditCoverage(levels, solutions).passed());

    writeText(draftFile, draftText);
    CHECK(hasKind(solution::reconcileStore(levels, solutions), solution::StoreChange::Kind::Moved));
    CHECK(!std::filesystem::exists(draftFile));
    const auto promoted = solution::parse(readText(file));
    CHECK(promoted.recordedFor == "level0/screen0");
    CHECK(promoted.levelDigest == draftDigest);
    CHECK(promoted.run == draftProof.run);
    CHECK(solution::auditCoverage(levels, solutions).passed());
}

void testCampaignTimedSolveStopsOnWinningCommit()
{
    TEST("campaign timed replay stops at the winning commit during continuous motion");
    const auto level = Level::loadFromDefinition(circlingPadDefinition, "campaign current");
    constexpr std::size_t winningFrameCount = 31;
    std::vector<solution::TimedFrame> frames(winningFrameCount + 1);
    for (auto& frame : frames) {
        frame.elapsedSeconds = 1.0f / 32.0f;
    }
    frames[15].input.right.pressed = true;
    frames[19].input.right.pressed = true;
    // The hero reaches the End at 31/32 second. The pad's next leg ends
    // at one second, also within the last frame.
    frames[winningFrameCount - 1].elapsedSeconds *= 2.0f;
    frames.back().input.left.pressed = true;

    const auto play = [&](bool playingDraft) {
        GameplaySession session;
        session.reset(level);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        for (std::size_t frame = 0; frame < winningFrameCount; ++frame) {
            const auto update = GameplayLoop::update(level, session, presentation,
                frames[frame].input, frames[frame].elapsedSeconds, playingDraft);
            const bool winningFrame = frame + 1 == winningFrameCount;
            CHECK(update.screenSolved == (winningFrame && !playingDraft));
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
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 0), circlingPadDefinition);
    const auto changes = solution::reconcileStore(levels, solutions, solution::SolveToStore {
        .name = "level0/screen0",
        .definition = circlingPadDefinition,
        .frames = frames,
        .playingDraft = false,
    });
    CHECK(hasKind(changes, solution::StoreChange::Kind::Saved));
    const auto file = solutions / solution::fileNameFor({ 0, 0 });
    CHECK(std::filesystem::is_regular_file(file));
    if (!std::filesystem::is_regular_file(file)) return;
    const auto stored = solution::parse(readText(file));
    CHECK(stored.run.inputCount == 2);
    CHECK(stored.run.frames.size() == winningFrameCount);
    CHECK(stored.run.finalState == campaign);
    CHECK(!stored.run.playingDraft);
    CHECK(solution::replay(level, stored).passed);
    auto wrongMode = stored;
    wrongMode.run.playingDraft = true;
    CHECK(!solution::replay(level, wrongMode).passed);
    CHECK(solution::auditCoverage(levels, solutions).passed());
}

void testStoreRejectsIncompleteTimedCapture()
{
    TEST("the store only publishes a complete timed capture");
    const auto level = Level::loadFromDefinition(coverageWalkDefinition, "timed walk");
    ScopedTestDirectory temp("sokoban-solution-timed-first");
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 0), coverageWalkDefinition);
    solution::SolveToStore solve {
        .name = "level0/screen0",
        .definition = coverageWalkDefinition,
        .playingDraft = false,
    };
    const auto file = solutions / solution::fileNameFor({ 0, 0 });
    CHECK(hasKind(solution::reconcileStore(levels, solutions, solve),
        solution::StoreChange::Kind::NotRecorded));
    CHECK(!std::filesystem::exists(file));
    solve.frames = timedMoves(std::array { PlayerInput::Right });
    CHECK(hasKind(solution::reconcileStore(levels, solutions, solve),
        solution::StoreChange::Kind::NotRecorded));
    CHECK(!std::filesystem::exists(file));

    solve.frames = timedMoves(std::array { PlayerInput::Right, PlayerInput::Right });
    CHECK(hasKind(solution::reconcileStore(levels, solutions, solve),
        solution::StoreChange::Kind::Saved));
    CHECK(std::filesystem::is_regular_file(file));
    if (!std::filesystem::is_regular_file(file)) return;
    const auto stored = solution::parse(readText(file));
    CHECK(stored.run.inputCount == 2);
    CHECK(solution::replay(level, stored).passed);
}

void testStoreKeepsOneShortestRecordingPerScreen()
{
    TEST("storeKeepsOneShortestRecordingPerScreen");
    using Kind = solution::StoreChange::Kind;
    ScopedTestDirectory temp("sokoban-solution-store");
    const std::filesystem::path levels = temp.path() / "levels";
    const std::filesystem::path solutions = temp.path() / "solutions";
    const std::filesystem::path screen =
        screenFilePath(levelDirectoryPath(levels, 0), 0);
    const std::filesystem::path screenFile =
        solutions / solution::fileNameFor({ .level = 0, .screen = 0 });
    writeScreen(screen, walkAndPushDefinition);

    const std::vector<PlayerInput> shortest {
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Down, PlayerInput::Up,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    std::vector<PlayerInput> longer { PlayerInput::Right, PlayerInput::Left };
    longer.insert(longer.end(), shortest.begin(), shortest.end());

    // A longer solve is saved when nothing is stored yet...
    auto changes = solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr", walkAndPushDefinition, timedMoves(longer) });
    CHECK(hasKind(changes, Kind::Saved));
    CHECK(inputCountIn(screenFile) == longer.size());
    // ...replaced by a shorter one, which is then kept over a longer one.
    changes = solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr", walkAndPushDefinition, timedMoves(shortest) });
    CHECK(hasKind(changes, Kind::Saved));
    CHECK(inputCountIn(screenFile) == shortest.size());
    changes = solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr", walkAndPushDefinition, timedMoves(longer) });
    CHECK(hasKind(changes, Kind::KeptExisting));
    CHECK(!hasKind(changes, Kind::Saved));
    CHECK(inputCountIn(screenFile) == shortest.size());

    // A solve that does not replay is reported and stores nothing.
    changes = solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr", walkAndPushDefinition,
            timedMoves(std::array { PlayerInput::Right }) });
    CHECK(hasKind(changes, Kind::NotRecorded));

    // A draft that is not on disk waits in drafts/...
    Level::Definition draft = walkAndPushDefinition;
    draft.layers[1][0] = "C     ";
    draft.layers[1][2] = "     E";
    const std::vector<PlayerInput> draftInputs {
        PlayerInput::Down, PlayerInput::Down, PlayerInput::Right, PlayerInput::Right,
        PlayerInput::Right, PlayerInput::Right, PlayerInput::Right,
    };
    changes = solution::reconcileStore(levels, solutions,
        solution::SolveToStore { "screen0.scr (draft)", draft, timedMoves(draftInputs) });
    CHECK(hasKind(changes, Kind::Saved));
    const std::filesystem::path draftFile = solutions / "drafts" /
        (solution::digestText(solution::levelDigest(draft)) + ".solution");
    CHECK(std::filesystem::is_regular_file(draftFile));
    CHECK(inputCountIn(screenFile) == shortest.size());

    // ...and takes the screen's file once the draft is saved. The old
    // recording is parked in drafts/ rather than lost.
    writeScreen(screen, draft);
    changes = solution::reconcileStore(levels, solutions);
    CHECK(hasKind(changes, Kind::Moved));
    CHECK(inputCountIn(screenFile) == draftInputs.size());
    CHECK(!std::filesystem::exists(draftFile));
    const std::filesystem::path parked = solutions / "drafts" /
        (solution::digestText(solution::levelDigest(walkAndPushDefinition)) +
            ".solution");
    CHECK(std::filesystem::is_regular_file(parked));

    // Undoing the edit brings the original recording back.
    writeScreen(screen, walkAndPushDefinition);
    changes = solution::reconcileStore(levels, solutions);
    CHECK(inputCountIn(screenFile) == shortest.size());
    CHECK(std::filesystem::is_regular_file(draftFile));
    CHECK(!std::filesystem::exists(parked));

    // Nothing to do leaves everything alone.
    CHECK(solution::reconcileStore(levels, solutions).empty());
}

void testStorePrefersPassingRecordingsOverShorterInvalidOnes()
{
    TEST("storePrefersPassingRecordingsOverShorterInvalidOnes");
    using Kind = solution::StoreChange::Kind;
    const auto level = Level::loadFromDefinition(coverageWalkDefinition, "coverage walk");
    auto invalid = coverageWalkSolution();
    ++invalid.run.finalState.players.at(0).cell.x;
    CHECK(!solution::replay(level, invalid).passed);
    const auto invalidText = solution::serialize(invalid);
    const std::vector<PlayerInput> longer { PlayerInput::Right, PlayerInput::Left, PlayerInput::Right, PlayerInput::Right };

    for (const bool savedScreen : { false, true }) {
        ScopedTestDirectory temp("sokoban-solution-store-verify");
        const auto levels = temp.path() / "levels";
        const auto solutions = temp.path() / "solutions";
        const auto draft = solutions / "drafts" /
            (solution::digestText(invalid.levelDigest) + ".solution");
        const auto canonical = solutions / solution::fileNameFor({ 0, 0 });
        const auto& path = savedScreen ? canonical : draft;
        if (savedScreen) {
            writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 0), coverageWalkDefinition);
        }
        writeText(path, invalidText);

        CHECK(solution::reconcileStore(levels, solutions).empty());
        CHECK(readText(path) == invalidText);

        const auto changes = solution::reconcileStore(levels, solutions,
            solution::SolveToStore { "coverage walk", coverageWalkDefinition, timedMoves(longer) });
        CHECK(hasKind(changes, Kind::Saved));
        CHECK(!hasKind(changes, Kind::KeptExisting));
        const auto passing = readText(path);
        CHECK(solution::replay(level, solution::parse(passing)).passed);
        CHECK(inputCountIn(path) == longer.size());

        if (savedScreen) {
            // Reconcile-only must promote a passing draft even when the
            // current screen already has a shorter, broken recording.
            writeText(draft, passing);
            writeText(canonical, invalidText);
            CHECK(hasKind(solution::reconcileStore(levels, solutions), Kind::Moved));
            CHECK(solution::replay(level, solution::parse(readText(canonical))).passed);
            CHECK(!std::filesystem::exists(draft));
        }
    }
}

void testStoreRestoresOriginalsWhenPublicationFails()
{
    TEST("storeRestoresOriginalsWhenPublicationFails");
    const Level::Definition revised { .layers = { { "...." }, { "C  E" } } };
    const auto level = Level::loadFromDefinition(revised, "revised coverage walk");
    const std::vector<PlayerInput> inputs { PlayerInput::Right, PlayerInput::Right, PlayerInput::Right };
    const auto recording = solution::recordTimed(level, revised, timedMoves(inputs), "draft");
    CHECK_MESSAGE(recording.solved, recording.error.c_str());
    const auto original = coverageWalkSolution();
    const auto originalText = solution::serialize(original);
    const auto draftText = solution::serialize(recording.solution);

    for (const bool afterInstall : { false, true }) {
        ScopedTestDirectory temp("sokoban-solution-store-rollback");
        const auto levels = temp.path() / "levels";
        const auto solutions = temp.path() / "solutions";
        const auto canonical = solutions / solution::fileNameFor({ 0, 0 });
        const auto draft = solutions / "drafts" /
            (solution::digestText(recording.solution.levelDigest) + ".solution");
        const auto parked = solutions / "drafts" /
            (solution::digestText(original.levelDigest) + ".solution");
        const auto coverage = solutions / "coverage.json";
        writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 0), revised);
        writeText(canonical, originalText);
        writeText(draft, draftText);
        writeText(coverage, "{\"format\":1,\"drafts\":[]}\n");

        // Two replacements and two backups are staged first. One live file
        // is then installed before the second publication reports failure.
        atomicFile::failReplaceAfterForTesting(5, std::errc::permission_denied, afterInstall);
        bool failed = false;
        try {
            (void)solution::reconcileStore(levels, solutions);
        } catch (const std::system_error& error) {
            failed = error.code() == std::make_error_code(std::errc::permission_denied);
        }
        CHECK(failed);
        CHECK(readText(canonical) == originalText);
        CHECK(readText(draft) == draftText);
        CHECK(!std::filesystem::exists(parked));
        CHECK(readText(coverage) == "{\"format\":1,\"drafts\":[]}\n");

        CHECK(hasKind(solution::reconcileStore(levels, solutions), solution::StoreChange::Kind::Moved));
        CHECK(solution::replay(level, solution::parse(readText(canonical))).passed);
        CHECK(readText(parked) == originalText);
        CHECK(!std::filesystem::exists(draft));
    }
}

void testCoverageRequiresCurrentPassingRecording()
{
    TEST("coverageRequiresCurrentPassingRecording");
    ScopedTestDirectory temp("sokoban-solution-coverage-current");
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    const auto screen = screenFilePath(levelDirectoryPath(levels, 0), 0);
    const auto recordingFile = solutions / solution::fileNameFor({ 0, 0 });
    writeScreen(screen, coverageWalkDefinition);

    const auto missing = solution::auditCoverage(levels, solutions);
    CHECK(!missing.passed());
    CHECK(missing.screens == 1 && missing.replayed == 0 && missing.drafts == 0);
    CHECK(missing.errors.size() == 1);
    CHECK(hasDiagnostic(missing.errors, "level0/screen0: missing current recording"));

    writeText(recordingFile, solution::serialize(coverageWalkSolution()));
    const auto current = solution::auditCoverage(levels, solutions);
    CHECK(current.passed());
    CHECK(current.screens == 1 && current.replayed == 1 && current.drafts == 0);
    CHECK(current.notes.empty());

    // The old recording still has this screen's filename and valid syntax,
    // but changing gameplay content must make coverage fail until re-recorded.
    Level::Definition changed { .layers = { { "...." }, { "C  E" } } };
    CHECK(solution::levelDigest(changed) != solution::levelDigest(coverageWalkDefinition));
    writeScreen(screen, changed);
    const auto stale = solution::auditCoverage(levels, solutions);
    CHECK(!stale.passed());
    CHECK(stale.screens == 1 && stale.replayed == 0 && stale.drafts == 0);
    CHECK(stale.errors.size() == 1);
    CHECK(hasDiagnostic(stale.errors, "level0/screen0: missing current recording"));
    CHECK(hasDiagnostic(stale.notes, "level0-screen0.solution: matches no current screen"));
}

void testCoverageRejectsMatchingDigestWithInvalidReplay()
{
    TEST("coverageRejectsMatchingDigestWithInvalidReplay");
    ScopedTestDirectory temp("sokoban-solution-coverage-replay");
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    writeScreen(screenFilePath(levelDirectoryPath(levels, 0), 0), coverageWalkDefinition);
    auto invalid = coverageWalkSolution();
    ++invalid.run.finalState.players.at(0).cell.x;
    writeText(solutions / solution::fileNameFor({ 0, 0 }), solution::serialize(invalid));
    writeText(solutions / "zz-passing.solution", solution::serialize(coverageWalkSolution()));

    const auto report = solution::auditCoverage(levels, solutions);
    CHECK(!report.passed());
    CHECK(report.screens == 1 && report.replayed == 0 && report.drafts == 0);
    CHECK(report.errors.size() == 1);
    CHECK(hasDiagnostic(report.errors, "level0/screen0 (level0-screen0.solution)"));
    CHECK(hasDiagnostic(report.errors, "frame 2 of 2"));
    CHECK(hasDiagnostic(report.errors, "should be 3 but is 2"));

    // A draft exempts missing coverage, not a matching recording that now
    // disagrees with the rules.
    writeDraftCoverage(solutions, { 0, 0 }, coverageWalkDefinition,
        "Puzzle draft awaiting review.");
    const auto exempted = solution::auditCoverage(levels, solutions);
    CHECK(!exempted.passed());
    CHECK(exempted.screens == 1 && exempted.replayed == 0 && exempted.drafts == 1);
    CHECK(hasDiagnostic(exempted.errors, "frame 2 of 2"));
    CHECK(hasDiagnostic(exempted.errors, "should be 3 but is 2"));
}

void testCoverageDraftMustMatchCurrentScreenAndHaveReason()
{
    TEST("coverageDraftMustMatchCurrentScreenAndHaveReason");
    ScopedTestDirectory temp("sokoban-solution-coverage-draft");
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    const auto screen = screenFilePath(levelDirectoryPath(levels, 0), 0);
    const Level::Definition draft { .layers = { { "..." }, { "C  " } } };
    constexpr std::string_view reason = "Mechanics draft has no completion objective.";
    writeScreen(screen, draft);
    writeDraftCoverage(solutions, { 0, 0 }, draft, reason);

    const auto current = solution::auditCoverage(levels, solutions);
    CHECK(current.passed());
    CHECK(current.screens == 1 && current.replayed == 0 && current.drafts == 1);
    CHECK(current.notes.size() == 1);
    CHECK(hasDiagnostic(current.notes, "level0/screen0: draft: Mechanics draft"));

    CHECK(std::filesystem::remove(solutions / "coverage.json"));
    const auto unlisted = solution::auditCoverage(levels, solutions);
    CHECK(!unlisted.passed());
    CHECK(unlisted.screens == 1 && unlisted.drafts == 0);
    CHECK(hasDiagnostic(unlisted.errors, "level0/screen0: missing current recording"));
    writeDraftCoverage(solutions, { 0, 0 }, draft, reason);

    Level::Definition changed = draft;
    changed.layers[1][0] = "CI ";
    CHECK(solution::levelDigest(changed) != solution::levelDigest(draft));
    writeScreen(screen, changed);
    const auto stale = solution::auditCoverage(levels, solutions);
    CHECK(!stale.passed());
    CHECK(stale.screens == 1 && stale.replayed == 0 && stale.drafts == 0);
    CHECK(hasDiagnostic(stale.errors, "level0/screen0: draft changed"));
    CHECK(hasDiagnostic(stale.errors, "level0/screen0: missing current recording"));

    writeScreen(screen, draft);
    writeDraftCoverage(solutions, { 0, 0 }, draft, "   ");
    const auto unexplained = solution::auditCoverage(levels, solutions);
    CHECK(!unexplained.passed());
    CHECK(unexplained.drafts == 0);
    CHECK(hasDiagnostic(unexplained.errors, "coverage.json: draft needs a nonempty reason"));
    CHECK(hasDiagnostic(unexplained.errors, "level0/screen0: missing current recording"));

    writeDraftCoverage(solutions, { 0, 0 }, draft, reason);
    CHECK(std::filesystem::remove(screen));
    const auto missing = solution::auditCoverage(levels, solutions);
    CHECK(!missing.passed());
    CHECK(missing.screens == 0 && missing.drafts == 0);
    CHECK(hasDiagnostic(missing.errors,
        "level0/screen0: coverage exception names a missing screen"));
}

void testCoverageEnumeratesBeyondLevelAndScreenGaps()
{
    TEST("coverageEnumeratesBeyondLevelAndScreenGaps");
    ScopedTestDirectory temp("sokoban-solution-coverage-gaps");
    const auto levels = temp.path() / "levels";
    const auto solutions = temp.path() / "solutions";
    const std::vector<LevelLocation> locations { { 0, 0 }, { 0, 2 }, { 2, 0 }, { 4, 3 } };
    for (const auto location : locations) {
        writeScreen(screenFilePath(levelDirectoryPath(levels, location.level), location.screen),
            coverageWalkDefinition);
    }
    const auto missing = solution::auditCoverage(levels, solutions);
    CHECK(!missing.passed());
    CHECK(missing.screens == locations.size());
    CHECK(missing.replayed == 0 && missing.drafts == 0);
    CHECK(missing.errors.size() == locations.size());
    for (const auto location : locations) {
        CHECK(hasDiagnostic(missing.errors,
            "level" + std::to_string(location.level) + "/screen" +
                std::to_string(location.screen) + ": missing current recording"));
    }

    // One matching gameplay digest covers each identical screen regardless of
    // gaps or filenames; every discovered screen must still be replayed.
    writeText(solutions / solution::fileNameFor({ 0, 0 }),
        solution::serialize(coverageWalkSolution()));
    const auto covered = solution::auditCoverage(levels, solutions);
    CHECK(covered.passed());
    CHECK(covered.screens == locations.size() && covered.replayed == locations.size());
    CHECK(covered.drafts == 0);
}

void testCoverageRejectsDuplicateNumericScreenLocations()
{
    TEST("coverageRejectsDuplicateNumericScreenLocations");
    for (const bool aliasLevel : { false, true }) {
        ScopedTestDirectory temp("sokoban-solution-coverage-alias");
        const auto levels = temp.path() / "levels";
        const auto solutions = temp.path() / "solutions";
        const auto screen = screenFilePath(levelDirectoryPath(levels, 1), 0);
        const auto alias = aliasLevel
            ? levels / "level01" / "screen0.scr"
            : levels / "level1" / "screen00.scr";
        writeScreen(screen, coverageWalkDefinition);
        writeScreen(alias, coverageWalkDefinition);
        writeText(solutions / solution::fileNameFor({ 1, 0 }),
            solution::serialize(coverageWalkSolution()));

        const auto report = solution::auditCoverage(levels, solutions);
        CHECK(!report.passed());
        CHECK(report.screens == 1 && report.replayed == 1 && report.drafts == 0);
        CHECK(report.errors.size() == 1);
        CHECK(hasDiagnostic(report.errors, "level1/screen0: duplicate screen location"));
        CHECK(hasDiagnostic(report.errors, screen.string()));
        CHECK(hasDiagnostic(report.errors, alias.string()));
    }
}

void testCurrentCampaignHasCompletePassingSolutionCoverage()
{
    TEST("currentCampaignHasCompletePassingSolutionCoverage");
    const auto started = std::chrono::steady_clock::now();
    const std::filesystem::path root = SOKOBAN_TEST_SOURCE_DIR;
    const auto report = solution::auditCoverage(root / "levels", root / "solutions");
    std::string diagnostics = "Current campaign solution coverage failed:";
    for (const auto& error : report.errors) diagnostics += "\n  " + error;
    CHECK_MESSAGE(report.passed(), diagnostics.c_str());
    CHECK(report.screens > 0);
    for (const auto& note : report.notes) std::cout << "  note: " << note << '\n';
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();
    std::cout << "  audited " << report.screens << " puzzle screens: "
              << report.replayed << " current recordings replayed, " << report.drafts
              << " reviewed drafts in " << seconds << " s\n";
}

} // namespace

int main()
{
    try {
        testEngineerGemActionsAndInventorySurviveSolutionReplay();
        testForcePushConsumptionAndGrantSurviveSolutionReplay();
        testRedGateUnlockStateSurvivesSolutionRoundTrip();
        testStateDigestTracksMechanicalStateAndController();
        testDruidTransformationSurvivesSolutionReplay();
        testRecordSerializeParse();
        testCanonicalCharacterNamesInRecordings();
        testWardrobeStateSurvivesSolutionRoundTrip();
        testLeverStateSurvivesSolutionRoundTrip();
        testDigestTracksGameplayContentOnly();
        testCoveredButtonDigestSurvivesLevelRoundTrip();
        testTimedSolveReplaysAndStoresWhileCurrentKeepsMoving();
        testCampaignTimedSolveStopsOnWinningCommit();
        testStoreRejectsIncompleteTimedCapture();
        testStoreKeepsOneShortestRecordingPerScreen();
        testStorePrefersPassingRecordingsOverShorterInvalidOnes();
        testStoreRestoresOriginalsWhenPublicationFails();
        testCoverageRequiresCurrentPassingRecording();
        testCoverageRejectsMatchingDigestWithInvalidReplay();
        testCoverageDraftMustMatchCurrentScreenAndHaveReason();
        testCoverageEnumeratesBeyondLevelAndScreenGaps();
        testCoverageRejectsDuplicateNumericScreenLocations();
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
