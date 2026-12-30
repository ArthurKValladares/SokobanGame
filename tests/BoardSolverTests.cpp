// The solver of the level tool: that it plays as the game does, that it takes
// only those states for one that play the same, and that its answers are right.

#include "TestHarness.hpp"

#include "engine/BoardPositions.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/BoardSolver.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/LevelTool.hpp"
#include "engine/Lookup.hpp"
#include "engine/MoveScript.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/Solution.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/TileTypes.hpp"

#include "ScopedTestDirectory.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef SOKOBAN_TEST_SOURCE_DIR
#error "SOKOBAN_TEST_SOURCE_DIR must name the repository root"
#endif

namespace {

using namespace sokoban;

const std::filesystem::path root { SOKOBAN_TEST_SOURCE_DIR };

Puzzle boardOf(std::string_view drawing)
{
    return Puzzle::loadFromDefinition(boardSketch::parse(drawing), "drawing");
}

struct NamedBoard {
    std::string name;
    Puzzle puzzle;
};

// Every shipped level that comes to rest, and what those do not have.
std::vector<NamedBoard> manyBoards()
{
    std::vector<NamedBoard> boards;
    for (const auto& entry : loadPuzzleCatalog(root / "campaign").puzzles)
        boards.push_back({ entry.name, Puzzle::loadFromDefinition(Puzzle::loadDefinitionFromFile(entry.path), entry.name) });
    boards.push_back({ "force push", boardOf("key f  force push\nboard\n......\n.fC.R.\n...R..\n.....E\n") });
    boards.push_back({ "thief", boardOf("hero thief\nboard\n.....\n.RCR.\n.~~~.\n....E\n") });
    boards.push_back({ "bard", boardOf("hero bard\nboard\n.....\n.RC..\n..#R.\n....E\n") });
    boards.push_back({ "portals", boardOf(
        "hero thief\nkey s  portal south\nkey e  portal east\nboard\nsP.P.\n.....\nRCe.R\n__G__\n__E__\n") });
    boards.push_back({ "ice and belts", boardOf("board\n......\n.CI..#\n..>>v.\n..R...\n.....E\n") });
    boards.push_back({ "engineer", boardOf(
        "hero engineer\nkey g  gem\nkey r  gem receiver\nboard\n.....\n.Cg.r\n..g..\n....E\n") });
    boards.push_back({ "gate opened by a swap", boardOf(
        "key c  crystal\nkey m  magic mirror north-west\nkey M  magic mirror north-east\nboard\n"
        "....C....\n.........\n......c..\n.........\nE.G.m.M.P\n") });
    // Rocks that wait on a belt until the hero in their way is gone.
    boards.push_back({ "belts that wait", boardOf("key a  rock red\nboard\n......\na>C.a.\n.R>...\n..^..E\n") });
    boards.push_back({ "witch and portals", boardOf(
        "hero witch\nkey s  portal south\nkey e  portal east\nboard\ns....\n..R..\n.C.e.\n...R.\n....E\n") });
    boards.push_back({ "bard and lamp", boardOf(
        "hero bard\nkey j  green beam emitter south\nkey g  gem on gem receiver\nboard\n#######___\n#.....#___\n#R..C.#___\n"
        "##..j.#___\n#######___\n___E______\n_________g\n") });
    boards.push_back({ "bard and crystal lamp", boardOf(
        "hero bard\nkey j  green crystal beam emitter south\nkey g  gem on gem receiver\nboard\n#######___\n#.....#___\n#R..C.#___\n"
        "##..j.#___\n#######___\n___E______\n_________g\n") });
    boards.push_back({ "wardrobes", boardOf(
        "key t  wardrobe thief\nkey v  wardrobe bard vertical\nboard\n.....\n.CtR.\n..v..\n.R...\n....E\n") });
    boards.push_back({ "fights", boardOf(
        "hero bard\nkey n  turret north\nkey w  turret west\nkey g  enemy gate\nboard\n#######\n#N..n.#\n#..#..#\n"
        "#.N..N#\n#.C.w.#\n###g###\n___E___\n") });
    boards.push_back({ "linked", boardOf("key a  rock red\nboard\n.....\n.Ca..\n..Ra.\n....E\n") });
    std::erase_if(boards, [](const NamedBoard& board) {
        return std::ranges::any_of(board.puzzle.movableTiles(), [](const auto& thing) { return tileTypeIsRobot(thing.type); });
    });
    return boards;
}

// Runs check(board) for all of them on several threads. It returns what is
// wrong, or nothing.
template <class Board, class Check>
void checkEach(const std::vector<Board>& boards, const Check& check)
{
    std::vector<std::string> wrong(boards.size());
    TaskSystem tasks(4);
    tasks.parallelFor(boards.size(), 1, [&](std::size_t begin, std::size_t end) {
        for (std::size_t index = begin; index < end; ++index) wrong[index] = check(boards[index]);
    });
    for (const std::string& message : wrong) CHECK_MESSAGE(message.empty(), message.c_str());
}

GameplayLoop::InputFrame pressed(char key)
{
    GameplayLoop::InputFrame input;
    switch (key) {
    case 'U': input.up = { true, true }; break;
    case 'D': input.down = { true, true }; break;
    case 'L': input.left = { true, true }; break;
    case 'R': input.right = { true, true }; break;
    case 'A': input.interactPressed = true; break;
    default: input.handleGemPressed = true; break;
    }
    return input;
}

// The game as it runs, a frame at a time. Returns whether it came to rest.
bool playFrames(const Puzzle& puzzle, GameplaySession& session, GameplayPresentation& presentation,
    GameplayLoop::InputFrame input)
{
    int resting = 0;
    for (int frame = 0; frame < 600 && resting < 3; ++frame) {
        const auto result = GameplayLoop::update(puzzle, session, presentation, input, 1.0f / 60.0f, false);
        input = {};
        if (result.puzzleSolved) return true;
        resting = session.moving() ? 0 : resting + 1;
    }
    return resting == 3;
}

void testMovesAreThoseOfTheGame()
{
    TEST("a move of the solver does what it does in the game");
    checkEach(manyBoards(), [](const NamedBoard& board) -> std::string {
        const auto& [name, puzzle] = board;
        std::mt19937 random(7);
        const BoardMover mover(puzzle);
        GameplaySession session;
        GameplayPresentation presentation;
        const auto restart = [&] {
            session.reset(puzzle);
            presentation.resetEntities(session.state());
            return playFrames(puzzle, session, presentation, {});
        };
        const auto start = mover.start();
        if (!restart() || !start || !(session.state() == *start)) return name + " starts differently";
        for (int move = 0; move < 50; ++move) {
            if (random() % 8 == 0) session.cycleActiveHero();
            const auto moves = mover.moves(session.state());
            const char key = moves.at(random() % moves.size()).key;
            const auto expected = mover.after(session.state(), { key, session.activeHeroController() });
            const bool rested = playFrames(puzzle, session, presentation, pressed(key));
            if (expected.has_value() != rested || (rested && !(session.state() == *expected)))
                return name + ", move " + std::to_string(move) + " " + key;
            if (!rested || rules::anyPlayerDead(session.state()) || rules::isAtUnlockedEnd(puzzle, session.state()))
                (void)restart();
        }
        return {};
    });
}

void testSameStatesPlayTheSame()
{
    TEST("states that the solver takes for one play the same");
    std::atomic<std::size_t> pairs = 0;
    checkEach(manyBoards(), [&](const NamedBoard& board) -> std::string {
        const auto& [name, puzzle] = board;
        const BoardMover mover(puzzle);
        const auto start = mover.start();
        if (!start) return name + " never rests";
        std::vector<GameState> states { *start };
        std::vector<GameState> played { mover.played(*start) };
        for (std::size_t at = 0; at < states.size() && states.size() < 150; ++at) {
            for (const BoardMove move : mover.moves(states[at])) {
                const auto next = mover.after(states[at], move);
                if (!next || rules::anyPlayerDead(*next) || contains(states, *next)) continue;
                const GameState nextPlayed = mover.played(*next);
                if (const auto twin = std::ranges::find(played, nextPlayed); twin != played.end()) {
                    const GameState& other = states[static_cast<std::size_t>(twin - played.begin())];
                    ++pairs;
                    for (const BoardMove then : mover.moves(*next)) {
                        const auto left = mover.after(*next, then);
                        const auto right = mover.after(other, then);
                        if (left.has_value() != right.has_value() ||
                            (left && !(mover.played(*left) == mover.played(*right))))
                            return name + ", after " + then.key;
                    }
                }
                states.push_back(*next);
                played.push_back(nextPlayed);
            }
        }
        return {};
    });
    CHECK_MESSAGE(pairs > 200, "there were enough such states to compare");
}

// What is wrong with what the mover says about a position without the rules.
std::string shortcutTrouble(const Puzzle& puzzle, const BoardMover& mover, const GameState& state, std::size_t& taken)
{
    for (const auto& [direction, key] : { std::pair { MoveDirection::Up, 'U' }, std::pair { MoveDirection::Down, 'D' },
             std::pair { MoveDirection::Left, 'L' }, std::pair { MoveDirection::Right, 'R' } }) {
        for (std::size_t hero = 0; hero < state.players.size(); ++hero) {
            const auto to = state.players[hero].dead ? std::nullopt : mover.plainStep(state, hero, direction);
            if (!to) continue;
            ++taken;
            GameState expected = state;
            expected.players[hero].cell = *to;
            expected.players[hero].facing = direction;
            const auto real = mover.after(state, { key, rules::playerControllerId(state, hero) });
            const bool drowned = real && *to == state.players[hero].cell && rules::anyPlayerDead(*real);
            if (!real || (!drowned && !(mover.played(*real) == mover.played(expected))))
                return std::string("a step ") + key + " is not plain";
        }
    }
    if (!mover.mayActivate(state)) {
        ++taken;
        if (rules::activate(puzzle, state)) return "the activate key does something";
    }
    return {};
}

void testShortcuts()
{
    TEST("what the solver works out without the rules is what they say");
    std::atomic<std::size_t> taken = 0;
    checkEach(manyBoards(), [&](const NamedBoard& board) -> std::string {
        const auto& [name, puzzle] = board;
        const BoardMover mover(puzzle);
        std::mt19937 random(11);
        std::vector<GameState> states { mover.start().value() };
        std::size_t shortcuts = 0;
        // A walk at random gets further away than one through all positions.
        for (int move = 0; move < 300; ++move) {
            const auto moves = mover.moves(states.back());
            const auto next = mover.after(states.back(), moves.at(random() % moves.size()));
            if (!next || rules::anyPlayerDead(*next)) continue;
            states.push_back(*next);
        }
        StatePacker packer;
        StatePacker::Words layout;
        StatePacker::Words heroes;
        for (GameState& state : states) {
            if (const std::string trouble = shortcutTrouble(puzzle, mover, state, shortcuts); !trouble.empty())
                return name + ": " + trouble;
            const GameState before = state;
            if (!packer.packLayout(state, layout) || !packer.packHeroes(state.players, heroes)) {
                packer.learn(state);
                if (!packer.packLayout(state, layout) || !packer.packHeroes(state.players, heroes)) return name + " cannot be packed";
            }
            GameState again;
            packer.unpackLayout(layout, again);
            packer.unpackHeroes(heroes, again.players);
            if (!(state == before) || !(again == before)) return name + " changes when it is packed";
        }
        taken += shortcuts;
        return {};
    });
    CHECK_MESSAGE(taken > 5'000, "there were enough shortcuts to check");
}

void testPositionIndex()
{
    TEST("positions are found by their layout and heroes");
    PackedLists lists;
    PositionIndex index;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> expected;
    std::mt19937 random(3);
    for (std::uint32_t position = 0; position < 5'000; ++position) {
        const std::vector<PackedLists::Word> words { static_cast<PackedLists::Word>(random() % 40), 7, static_cast<PackedLists::Word>(random() % 3) };
        const std::uint32_t layout = lists.add(words);
        const std::uint32_t heroes = random() % 900;
        CHECK(lists.find(words) == layout && std::ranges::equal(lists[layout], words));
        const auto [entry, fresh] = expected.try_emplace({ layout, heroes }, position);
        CHECK(index.find(layout, heroes) == (fresh ? PositionIndex::none : entry->second));
        if (fresh) index.add(layout, heroes, position);
    }
    CHECK(lists.size() == 120 && lists.find(std::vector<PackedLists::Word> { 1, 2 }) == PackedLists::none);
    CHECK(std::ranges::all_of(expected, [&](const auto& entry) { return index.find(entry.first.first, entry.first.second) == entry.second; }));
}

void testAnswers()
{
    TEST("solutions and measures of small boards");
    const auto walk = solveBoard(boardOf("board\nC.E\n"));
    CHECK(walk.moves == 2 && walk.keys == "RR" && walk.changes == 0 && walk.luck == 0.0);
    CHECK(walk.boards == 1 && walk.deadBoards == 0 && walk.positions == 3);

    // The rock can be pushed onto the plate, or over the edge behind it.
    const auto push = solveBoard(boardOf("board\nC.R.P\n###G#\n###E#\n"));
    CHECK(push.moves == 5 && push.keys == "RRRDD" && push.changes == 2);
    CHECK(push.boards == 4 && push.deadBoards == 1);
    CHECK_MESSAGE(push.luck == 0.0, "only one thing can be done each time, and it is right");
    CHECK(push.steps.size() == 3 && push.steps[0].keys == "RR" &&
        push.steps[0].events == std::vector<std::string> { "rock 2,0 to 3,0" } &&
        push.steps[1].events == std::vector<std::string>({ "rock 3,0 to 4,0", "gate 3,1 opens" }) &&
        push.steps[2].keys == "DD" && push.steps[2].events.empty());

    // Only a thief pulls, and only the way through the wardrobe makes one.
    const std::string change = "key t  wardrobe thief";
    const std::string room = "\nboard\n#######\n#Ct...#\n###.PR#\n###G###\n###E###\n";
    const auto dressed = solveBoard(boardOf(change + room));
    CHECK(dressed.solvable() && std::ranges::any_of(dressed.steps, [](const BoardChange& step) {
        return contains(step.events, "paladin becomes thief");
    }));
    CHECK(solveBoard(boardOf(change + " vertical" + room)).impossible());

    CHECK(solveBoard(boardOf("board\nC#E\n")).impossible());
    const auto cut = solveBoard(boardOf("board\nC......\n.......\n......E\n"), { .positionLimit = 4 });
    CHECK(!cut.complete && !cut.solvable() && !cut.impossible());

    // The gate does not have to be used, as the floor beside it can be crossed.
    // Then the rock only has to be out of the way, wherever that is.
    const auto twoWays = solveBoard(boardOf("board\n.....\nC.R.P\n##~G#\n##.E#\n"), { .endingLimit = 5 });
    CHECK(twoWays.endingCount == 2 && twoWays.endings.size() == 2);
    CHECK(twoWays.endings.at(0).things == std::vector<std::string>({ "floor 2,2,0 breaks", "rock at 3,1" }) &&
        twoWays.endings.at(0).keys == "RRDDR" && twoWays.endings.at(0).moves == 5);
    CHECK(twoWays.endings.at(1).things == std::vector<std::string> { "rock at 4,1" } && twoWays.endings.at(1).keys == "RRRDD");
    const auto oneWay = solveBoard(boardOf("water 1\nboard\n%%%=%\nabove\nCR..E\n"), { .endingLimit = 5 });
    CHECK(oneWay.endingCount == 1 && oneWay.endings.at(0).things == std::vector<std::string> { "rock sunk at 3,0,2" });
    CHECK(push.endingCount == 0 && push.endings.empty());

    // Two heroes with room to walk soon make too many positions to look at in
    // order. Each only has to go to its end.
    const std::string halves = "key k  knight\nboard\nC.....#k......\n......#.......\n..R...G...R...\n"
        "......#.......\n.....P#.....P.\n......#.......\nE.....#......E\n";
    const auto guided = solveBoard(boardOf(halves), { .positionLimit = 10'000 });
    CHECK(guided.solvable() && !guided.shortest && !guided.complete && guided.positions > 10'000);
    CHECK(guided.moves == 18 && guided.keys == "DDDDDDCDDDDDDRRRRRR");

    // Whoever is behind the second key is not whoever starts.
    const auto pair = solveBoard(boardOf("key K  knight\nboard\nC.E\nK.E\n"));
    CHECK(pair.moves == 4 && pair.keys.size() == 5 && contains(pair.keys, 'C'));

    // Once on the belts, the rock never rests.
    const auto round = solveBoard(boardOf("board\nCR>v\n..^<\n.#..\n.#.E\n"));
    CHECK(round.restless && round.complete);
    CHECK(round.solvable() || !round.impossible());
    bool refused = false;
    try {
        (void)solveBoard(boardOf("key r  robot east\nboard\nC.E\nr..\n"));
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);

    TaskSystem tasks(3);
    const auto together = solveBoard(boardOf("board\nC.R.P\n###G#\n###E#\n"), { .tasks = &tasks });
    CHECK(together.keys == push.keys && together.positions == push.positions && together.luck == push.luck);
    const auto guidedTogether = solveBoard(boardOf(halves), { .positionLimit = 10'000, .tasks = &tasks });
    CHECK(guidedTogether.keys == guided.keys && guidedTogether.positions == guided.positions);
}

void testDifficulty()
{
    TEST("what a player does is counted in actions, and how hard that is");
    const auto difficultyOf = [](std::string_view drawing, BoardSolverOptions options = {}) {
        options.difficulty = true;
        const auto report = solveBoard(boardOf(std::string(drawing)), options);
        CHECK(report.difficulty.has_value());
        return report.difficulty.value_or(BoardDifficulty {});
    };
    const auto keysOf = [](const BoardDifficulty& difficulty) {
        std::vector<std::string> keys;
        for (const BoardAction& action : difficulty.actions) keys.push_back(action.keys);
        return keys;
    };
    using Keys = std::vector<std::string>;

    // The walk to the rock is part of pushing it, however far that goes.
    const auto push = difficultyOf("board\nC..R....P\n#######G#\n#######E#\n");
    CHECK(keysOf(push) == Keys({ "RRRRRRR", "DD" }) && push.keys == "RRRRRRRDD");
    CHECK(push.wrongWay == 0 && push.weaving == 1 && push.complete);
    CHECK(push.actions[0].effects.size() == 1 && push.actions[0].effects[0].before == 5 && push.actions[0].effects[0].after == 0);

    // Around a corner takes two pushes, and a walk between them that is not counted.
    const auto corner = difficultyOf("board\n.....#\nC.R..#\n.....#\n###PG#\n####E#\n");
    CHECK(corner.actions.size() == 3 && corner.score > push.score);

    // A thief who holds on to a rock takes it along, whichever way.
    const auto walk = difficultyOf("board\nC.E\n");
    CHECK(keysOf(walk) == Keys { "RR" } && walk.weaving == 0 && walk.wandering == 0.0 && walk.actions[0].effects.empty());

    // Copies of a hero walk together. What changes how they stand to each other is not just walking.
    const std::string mirrors = "key m  magic mirror south-east\nkey w  magic mirror south-west\nboard\nm.C.w\n.___.\n";
    const auto together = difficultyOf(mirrors + ".___.\nE___E\n");
    CHECK(keysOf(together) == Keys({ "A", "D" }) && together.actions[1].effects.empty());
    const auto apart = difficultyOf(mirrors + ".___E\nE___#\n");
    CHECK(keysOf(apart) == Keys({ "A", "D" }) && apart.actions[1].effects.size() == 1);

    // It is an estimate if there was too much to look at.
    const auto roughly = difficultyOf("board\n.........\nC..R....P\n#######.#\n#######G#\n#######E#\n",
        { .positionLimit = 40, .knownSolution = [] { return std::string("RRRRRRRDDD"); } });
    CHECK(!roughly.complete && keysOf(roughly) == Keys({ "RRRRRRR", "DDD" }));
    CHECK(!solveBoard(boardOf("board\nC#E\n"), { .difficulty = true }).difficulty);
    CHECK(!solveBoard(boardOf("board\nC.E\n")).difficulty);
}

void testMeasures()
{
    TEST("measures of a list of actions");
    // Which things each action moves, and how much further from their ends.
    const auto actionsOf = [](const std::vector<std::vector<std::pair<std::size_t, int>>>& list) {
        std::vector<BoardAction> actions;
        for (const auto& effects : list) {
            BoardAction& action = actions.emplace_back();
            for (const auto& [thing, further] : effects) action.effects.push_back({ .thing = thing, .before = 5, .after = 5 + further });
        }
        return actions;
    };
    const auto oneThenOther = actionsOf({ { { 1, -1 } }, { { 1, -1 } }, {}, { { 2, -1 } }, { { 2, -1 } } });
    const auto backAndForth = actionsOf({ { { 1, 2 } }, { { 2, -1 } }, { { 1, -1 } }, { { 2, -1 } } });
    CHECK(weavingOf(oneThenOther) == 2 && wrongWayActions(oneThenOther) == 0);
    CHECK(weavingOf(backAndForth) == 4 && wrongWayActions(backAndForth) == 1);
    CHECK(weavingOf(actionsOf({ {} })) == 0 && weavingOf(actionsOf({ { { 7, -1 } }, { { 7, -1 } } })) == 1);
    CHECK_MESSAGE(weavingOf(actionsOf({ { { 1, -1 }, { 2, 1 } }, { { 1, -1 }, { 2, -1 } } })) == 2, "both have to be kept in mind each time");
    CHECK(wrongWayActions(actionsOf({ { { 1, -1 }, { 2, 1 } } })) == 0);
    // Splitting off the third would take only three turns, but it is touched once.
    CHECK(weavingOf(actionsOf({ { { 1, -1 } }, { { 2, -1 } }, { { 1, -1 } }, { { 2, -1 } }, { { 3, -1 } }, { { 1, -1 } }, { { 2, -1 } }, { { 1, -1 } } })) > 3);

    // A straight line of boards, and the same with a way back and a dead end.
    const BoardChoices straight { .ends = { 1, 2, 2 }, .next = { 1, 2 }, .left = { 2, 1, 0 } };
    CHECK(wanderingOf(straight) == 2.0);
    const BoardChoices loose { .ends = { 2, 4, 4, 4 }, .next = { 1, 3, 0, 2 }, .left = { 2, 1, 0, BoardChoices::never } };
    CHECK(wanderingOf(loose) > 2.0 && wanderingOf(loose) == wanderingOf(loose));

    BoardDifficulty easy { .actions = oneThenOther, .weaving = 2, .wandering = 4.0 };
    BoardDifficulty hard = easy;
    hard.wandering = 400.0;
    CHECK(difficultyScore(hard) > difficultyScore(easy));
}

void testCampaignSolutions()
{
    TEST("shipped levels are solved in no more moves than their recordings");
    std::atomic<int> solved = 0;
    checkEach(loadPuzzleCatalog(root / "campaign").puzzles, [&](const auto& entry) -> std::string {
        const auto definition = Puzzle::loadDefinitionFromFile(entry.path);
        const Puzzle puzzle = Puzzle::loadFromDefinition(definition, entry.name);
        if (std::ranges::any_of(puzzle.movableTiles(), [](const auto& thing) { return tileTypeIsRobot(thing.type); })) return {};
        const auto report = solveBoard(puzzle, { .positionLimit = 500 });
        if (!report.solvable()) return report.impossible() ? entry.name + " cannot be solved" : "";
        ++solved;
        GameplaySession session;
        session.reset(puzzle);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        MoveScript script(report.keys);
        bool won = false;
        for (;;) {
            GameplayLoop::InputFrame input;
            if (script.advance(session, input) == MoveScript::Step::Done) break;
            won |= GameplayLoop::update(puzzle, session, presentation, input, 1.0f / 60.0f, true).draftSolved;
        }
        if (!won) return entry.name + " is not solved by " + report.keys;
        std::ifstream file(root / "solutions" / solution::fileNameFor(entry.id), std::ios::binary);
        if (!file || !report.shortest) return {};
        const auto recorded = solution::parse(std::string { std::istreambuf_iterator<char>(file), {} });
        return static_cast<std::size_t>(*report.moves) <= recorded.run.inputCount
            ? "" : entry.name + " was solved in fewer moves by a player";
    });
    CHECK(solved >= 4);
}

struct Answer {
    int code = 0;
    std::string text;

    [[nodiscard]] bool has(std::string_view part) const { return text.find(part) != std::string::npos; }
};

Answer run(const std::vector<std::string>& words)
{
    std::ostringstream out;
    const int code = runLevelTool(words, out);
    return { code, out.str() };
}

void testCommands()
{
    TEST("the level tool solves, rates and takes apart");
    const ScopedTestDirectory temp("board_solver");
    const auto file = [&](const char* name, std::string_view drawing) {
        const auto path = temp.path() / name;
        std::ofstream(path, std::ios::binary) << drawing;
        return path.string();
    };
    const std::string push = file("push.txt", "board\nC.R.P\n###G#\n###E#\n");
    const std::string never = file("never.txt", "board\nC#E\n");
    const auto solved = run({ "solve", push });
    CHECK(solved.code == 0 && solved.has("5 moves") && solved.has("RRRDD") && solved.has("2 changes") &&
        solved.has("25% dead ends: 1 of 4 boards") && solved.has("rock 3,0 to 4,0, gate 3,1 opens") &&
        solved.has("1 way for the board to be in the end:\n  5 moves  rock at 4,0") && solved.has("2 actions at least, 0 of them the wrong way"));
    const auto unsolved = run({ "solve", never });
    CHECK(unsolved.code == 1 && unsolved.has("cannot be solved"));
    CHECK(run({ "solve", push, "--limit", "0" }).has("no solution found"));
    CHECK(run({ "solve", push, "--limit", "many" }).code == 2);

    const auto rated = run({ "rate", push, never, file("robot.txt", "key r  robot east\nboard\nC.E\nr..\n") });
    CHECK(rated.code == 0 && rated.has("    2      5        2   0.0        25%     1") && rated.has(" none        -") &&
        rated.has("robot.txt: a board with a robot never rests"));

    const auto needs = run({ "needs", push });
    // The rock has to be pushed that far anyway, so the gate is for nothing.
    CHECK(needs.code == 0 && needs.has("without rock 2,0: cannot be solved") &&
        needs.has("without gate 3,1: no difference") && !needs.has("paladins"));
    // The rock is only in the way, and a wall would do as well.
    const auto idle = run({ "needs", file("idle.txt", "hero thief\nboard\n#R.\nC.E\n#..\n") });
    CHECK(idle.has("without rock 1,0: no difference") && idle.has("with a wall for rock 1,0: no difference") &&
        idle.has("without what its heroes can do, all being paladins: no difference") &&
        idle.has("makes no difference if it is gone: wall 0,0; wall 0,2"));
    CHECK(run({ "needs", never }).code == 1);
}

} // namespace

int main()
{
    testMovesAreThoseOfTheGame();
    testSameStatesPlayTheSame();
    testShortcuts();
    testPositionIndex();
    testAnswers();
    testDifficulty();
    testMeasures();
    testCampaignSolutions();
    testCommands();
    std::cout << (checks - failures) << '/' << checks << " board solver checks passed\n";
    return failures == 0 ? 0 : 1;
}
