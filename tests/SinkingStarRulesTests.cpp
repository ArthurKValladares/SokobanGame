// The rules that this game shares with Order of the Sinking Star, each on a
// board of a few cells. docs/level-design.md says where they come from.

#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/ActionPlan.hpp"
#include "engine/Beams.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <cmath>
#include <iostream>
#include <optional>
#include <utility>
#include <string>
#include <string_view>

namespace {

using namespace sokoban;
using enum MoveDirection;

Puzzle boardOf(std::string_view drawing)
{
    return Puzzle::loadFromDefinition(boardSketch::parse(drawing), "drawing");
}

GridPosition3 cell(int x, int y, int z = 1)
{
    return { x, y, z };
}

const GameState::Player& heroIn(const Puzzle& puzzle, const GameState& state, CharacterType who)
{
    return *std::ranges::find_if(state.players,
        [&](const auto& player) { return player.character.value_or(puzzle.character()) == who; });
}

// Where the keys lead, all pressed for one hero.
GameState after(const Puzzle& puzzle, std::string_view keys, std::optional<CharacterType> who = {})
{
    GameState state = rules::initialState(puzzle);
    for (const char key : keys) {
        if (key == 'A') {
            state = rules::activate(puzzle, state).value_or(state);
        } else {
            state = rules::scopedStep(puzzle, state,
                key == 'U' ? Up : key == 'D' ? Down : key == 'L' ? Left : Right, {},
                { .actors = { heroIn(puzzle, state, who.value_or(puzzle.character())).id } });
        }
        state = rules::settled(puzzle, state);
    }
    return state;
}

struct Game {
    Puzzle puzzle;
    GameplaySession session;
    GameplayPresentation presentation;

    explicit Game(Puzzle loaded) : puzzle(std::move(loaded))
    {
        session.reset(puzzle);
        session.setStepDurationSeconds(0.2f);
        presentation.resetEntities(session.state());
    }

    void run(GameplayLoop::InputFrame input = {}, float seconds = 0.01f)
    {
        (void)GameplayLoop::update(puzzle, session, presentation, input, seconds, true);
    }

    // How long the game is busy with what the input starts.
    float secondsFor(GameplayLoop::InputFrame input)
    {
        float seconds = 0.0f;
        do {
            run(input);
            input.left = input.right = input.up = input.down = {};
            seconds += 0.01f;
        } while (session.moving() && seconds < 10.0f);
        return seconds;
    }
};

constexpr std::string_view ledge = R"(hero knight
board
.....
.....
above
%%%..
%%%..
above
%%%..
%%%..
above
CR...
.....
)";

void testAFallTakesOneLayerAtATime()
{
    TEST("a fall takes one layer at a time, and the hero can walk under it");
    Game game(boardOf(ledge));
    // The rock starts at the third layer above the floor.
    game.run({ .right = { true, true } }, 0.2f);
    game.run({ .right = { true, true } }, 0.2f);
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 4));
    CHECK(rules::anythingFalls(game.puzzle, game.session.state()));
    int last = 4;
    for (int frame = 0; frame < 200 && rules::anythingFalls(game.puzzle, game.session.state()); ++frame) {
        game.run();
        const int layer = game.session.state().movables[0].cell.z;
        CHECK(layer == last || layer == last - 1);
        last = layer;
    }
    CHECK(last == 1);
    CHECK(!game.session.moving());

    // One undo takes the rock back to where it was before the push.
    game.run({ .undoPressed = true }, 0.6f);
    CHECK(game.session.state().movables[0].cell == cell(2, 0, 4));
    CHECK(game.session.state().players[0].cell == cell(1, 0, 4));
}

void testUndoAndCheckpointsDuringAFall()
{
    TEST("undo and a checkpoint both work while something falls");
    Game game(boardOf(ledge));
    game.run({ .right = { true, true } }, 0.2f);
    const GameState beforePush = game.session.state();
    game.run({ .right = { true, true } }, 0.2f);
    game.run({}, config::fallSecondsPerLayer + 0.001f);
    const GameState midAir = game.session.state();
    CHECK(midAir.movables[0].cell.z < 4 && midAir.movables[0].cell.z > 1);

    GameplaySession restored;
    CHECK(restored.restore(game.puzzle, game.session.snapshot()));
    CHECK(rules::anythingFalls(game.puzzle, restored.state()));

    game.run({ .undoPressed = true }, 0.6f);
    CHECK(game.session.state() == beforePush);

    GameplayPresentation presentation;
    presentation.resetEntities(restored.state());
    (void)GameplayLoop::update(game.puzzle, restored, presentation, {}, 1.0f, true);
    CHECK(restored.state().movables[0].cell == cell(3, 0, 1));
}

void testRunningAndTheSpeedOfTime()
{
    TEST("running halves a step, and time goes faster or slower");
    const auto walk = [](GameplayLoop::InputFrame input) {
        Game game(boardOf("board\nC...\n"));
        input.right = { true, false };
        return game.secondsFor(input);
    };
    const auto fall = [](GameplayLoop::InputFrame input) {
        Game game(boardOf(ledge));
        game.run({ .right = { true, true } }, 0.2f);
        game.run({ .right = { true, true } }, 0.2f);
        return game.secondsFor(input);
    };
    const auto near = [](float actual, float expected) { return std::abs(actual - expected) < 0.021f; };
    const float step = walk({});
    CHECK(near(step, 0.2f));
    CHECK(near(walk({ .runDown = true }), step / config::runSpeedMultiplier));
    CHECK(near(walk({ .fastTimeDown = true }), step / config::fastTimeScale));
    CHECK(near(walk({ .runSlowTimeDown = true }),
        step / (config::runSpeedMultiplier * config::slowTimeScale)));
    // A fall does not hurry because a hero runs.
    const float drop = fall({});
    CHECK(near(fall({ .runDown = true }), drop));
    CHECK(near(fall({ .fastTimeDown = true }), drop / config::fastTimeScale));
    CHECK(near(fall({ .runSlowTimeDown = true }) * config::slowTimeScale, drop));
}

void testHeroesMoveHeroes()
{
    TEST("the Thief, the Bard and the Witch move heroes");
    // Where the hero and the knight are after the hero walks right.
    const auto both = [](CharacterType who, std::string_view drawing) {
        const Puzzle puzzle = boardOf(drawing);
        const GameState state = after(puzzle, "R", who);
        return std::pair { heroIn(puzzle, state, who).cell, heroIn(puzzle, state, CharacterType::Knight).cell };
    };
    CHECK((both(CharacterType::Thief, "hero thief\nkey k  knight\nboard\nkC..\n") == std::pair { cell(2, 0), cell(1, 0) }));
    CHECK((both(CharacterType::Bard, "hero bard\nkey k  knight\nboard\nk.C..\n") == std::pair { cell(3, 0), cell(1, 0) }));
    CHECK((both(CharacterType::Witch, "hero witch\nkey k  knight\nboard\nC..k.\n") == std::pair { cell(3, 0), cell(0, 0) }));
}

void testArrivalsOnAHeadDoNotGoAlong()
{
    TEST("what arrives on a hero in the same step does not move or turn with that hero");
    // The Bard steps off the ledge while the Witch below walks out from under it.
    const Puzzle puzzle = boardOf("hero bard\nkey w  witch\nboard\n%w...\nabove\nC....\n");
    const GameState start = rules::initialState(puzzle);
    for (const bool bardFirst : { false, true }) {
        GameState state = start;
        if (bardFirst) std::swap(state.players[0], state.players[1]);
        const EntityId bard = heroIn(puzzle, state, CharacterType::Bard).id;
        state = rules::settled(puzzle,
            rules::scopedStep(puzzle, state, Right, {}, { .actors = { bard } }));
        CHECK(heroIn(puzzle, state, CharacterType::Witch).cell == cell(2, 0));
        CHECK(heroIn(puzzle, state, CharacterType::Bard).cell == cell(1, 0));
    }

    // One copy pushes a mirror onto the head of the other, who only turns.
    const Puzzle copies = boardOf(
        "hero paladin\nkey m  magic mirror south-east\nboard\n#C%%.\nabove\n..mC.\n");
    GameState state = rules::initialState(copies);
    state.players[1].controller = state.players[0].controller;
    state = rules::step(copies, state, Left);
    CHECK(state.players[0].cell == cell(1, 0));
    CHECK(rules::playerFacing(state.players[0]) == Left);
    CHECK(state.movables[0].cell == cell(1, 0, 2));
    CHECK(state.movables[0].quarterTurns == 0);
}

void testTheBardLetsGoOverAGapAndMovesARaft()
{
    TEST("what the Bard moves over water sinks, and a sunken crystal is a raft");
    const auto sunk = after(boardOf("hero bard\nboard\n.R=..\n.....\n..C..\n"), "R");
    CHECK(sunk.movables[0].cell == cell(2, 0));
    CHECK(sunk.movables[0].fallen);

    // The Bard pushes nothing out of the way.
    const auto blocked = after(boardOf("hero bard\nboard\n.CR#.\n"), "R");
    CHECK(blocked.players[0].cell == cell(1, 0));

    const Puzzle raft = boardOf("hero bard\nkey c  crystal\nboard\n......\n.c=...\n..====\n..C...\n");
    auto state = after(raft, "R");
    CHECK(state.movables[0].fallen && state.movables[0].cell == cell(2, 1));
    state = rules::settled(raft, rules::step(raft, state, Down));
    CHECK(state.movables[0].cell == cell(2, 1) || state.movables[0].cell == cell(2, 2));
}

void testLinesBendAtMirrors()
{
    TEST("the look of the Witch and the shot of a turret bend at a mirror");
    // She looks right, and the mirror sends her look down to the rock.
    const Puzzle puzzle = boardOf(
        "hero witch\nkey m  plain mirror south-west\nboard\nC..m.\n.....\n...R.\n");
    const auto swapped = after(puzzle, "R");
    CHECK(swapped.players[0].cell == cell(3, 2));
    CHECK(swapped.movables[0].cell == cell(3, 0) || swapped.movables[1].cell == cell(0, 0));

    // The hero walks into the line below the mirror.
    const Puzzle turret = boardOf(
        "key m  plain mirror south-west\nkey t  turret east\nboard\nt..m.\n.....\n..C..\n");
    CHECK(after(turret, "R").players[0].dead);
}

void testATreeStandsWhereItWasMade()
{
    TEST("the Druid makes a tree of a crystal, and nothing moves or drops it");
    const Puzzle puzzle = boardOf("hero druid\nkey c  crystal\nkey k  knight\nboard\n.Cc..\n....k\n");
    const auto tree = after(puzzle, "R");
    CHECK(tree.movables[0].type == TileType::Tree);
    CHECK(after(puzzle, "RR").movables[0].type == TileType::Crystal);

    GameState push = tree;
    push.players[1].cell = cell(3, 0);
    push = rules::step(puzzle, push, Left);
    CHECK(push.movables[0].cell == cell(2, 0));

    // In the air, too.
    GameState hanging = tree;
    hanging.movables[0].cell = cell(2, 0, 3);
    CHECK(!rules::anythingFalls(puzzle, hanging));
    hanging.movables[0].type = TileType::Crystal;
    CHECK(rules::anythingFalls(puzzle, hanging));
}

void testGatesThatLiftAndGatesOverAGoal()
{
    TEST("a lifting gate carries what stands on it, and a gate can cover a goal");
    const std::string plain = "key g  gate open\nboard\nCP.\n.g.\n";
    const std::string lifting = "key g  gate open lifting\nboard\nCP.\n.g.\n";
    for (const bool lifts : { false, true }) {
        const Puzzle puzzle = boardOf(lifts ? lifting : plain);
        GameState state = rules::initialState(puzzle);
        state.movables.push_back({ .id = 99, .type = TileType::Rock, .cell = cell(1, 1) });
        state = rules::settled(puzzle, rules::step(puzzle, state, Right));
        CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates()[0]));
        CHECK(state.movables[0].dead == !lifts);
        if (lifts) CHECK(state.movables[0].cell == cell(1, 1, 2));
    }

    const Puzzle goal = boardOf("key X  gate on goal\nboard\nRP.\n.CX\n");
    CHECK(!rules::isAtUnlockedEnd(goal, rules::initialState(goal)));
    GameState state = rules::initialState(goal);
    state.movables[0].cell = cell(1, 0);
    state = rules::settled(goal, rules::step(goal, state, Right));
    CHECK(state.players[0].cell == cell(2, 1));
    CHECK(rules::isAtUnlockedEnd(goal, state));
}

void testAGateLiftsIntoPinkLight()
{
    TEST("what a gate lifts into pink light goes along it");
    const Puzzle puzzle = loadWithBeamPower(boardSketch::parse(R"(key g  gate open lifting
key e  pink beam emitter east
key m  mirror down west
key f  grate floor
board
CP...
..g..
above
.....
.....
above
.....
f.f..
above
.....
e.m..
)"), "gate");
    GameState state = rules::initialState(puzzle);
    state.movables.push_back({ .id = 99, .type = TileType::Crystal, .cell = cell(2, 1) });
    state = rules::settled(puzzle, rules::step(puzzle, state, Right));
    CHECK(!rules::isGateOpen(puzzle, state, puzzle.gates()[0]));
    const auto& crystal = *std::ranges::find(state.movables, 99u, &GameState::Movable::id);
    CHECK(!crystal.dead);
    // Up to the mirror and back to the lamp, and from there it falls.
    CHECK(crystal.cell == cell(1, 1));
}

void testTheDruidReachesAlongPinkLight()
{
    TEST("the Druid changes what is where pink light would put them");
    Game game(loadWithBeamPower(boardSketch::parse(
        "hero druid\nkey e  pink beam emitter east\nkey c  crystal\nboard\ne.C..cR\n"), "druid"));
    game.run({ .right = { true, true } }, 0.2f);
    CHECK(game.session.takeBlockedSteps().empty());
    game.run({}, 0.4f);
    CHECK(game.session.state().players[0].cell == cell(2, 0));
    CHECK(game.session.state().movables[1].type == TileType::Tree ||
        game.session.state().movables[0].type == TileType::Tree);
}

void testTheDruidDoesNotReachUp()
{
    TEST("the Druid changes only what is in front, on the same level");
    // A crystal that lies still over the cell in front.
    const Puzzle still = boardOf(R"(hero druid
key c  crystal
board
C..
above
.:.
above
.c.
)");
    const auto stepped = after(still, "R");
    CHECK(stepped.movables[0].type == TileType::Crystal);
    CHECK(stepped.players[0].cell == cell(1, 0));

    // The level Test-Fall-Tree. A key that is pressed early waits until the crystal has
    // come down to the Druid, who does not walk under it into the shaft meanwhile.
    for (const int early : { 0, 5, 12, 20 }) {
        Game game(boardOf(R"(hero knight
key d  druid
key c  crystal
board
%%%%_%%%
%%%%%%%%
above
%%%%.%%%
...Ed...
above
%%%%...E
........
above
C.c.....
........
)"));
        const auto& state = game.session.state();
        const auto press = [&](GameplayLoop::InputFrame input, int frames) {
            game.run(input);
            for (int frame = 1; frame < frames; ++frame) game.run();
        };
        // The Druid is lower down and comes first.
        press({ .cycleHeroPressed = true }, 5);
        press({ .right = { true, true } }, 40);
        press({ .right = { true, true } }, 40);
        CHECK(state.movables[0].cell == cell(3, 0, 4));
        press({ .right = { true, true } }, 1 + early);
        game.run({ .cycleHeroPressed = true });
        press({ .up = { true, true } }, 150);
        CHECK(state.movables[0].type == TileType::Tree);
        CHECK(state.movables[0].cell == cell(4, 0, 2));
        CHECK(heroIn(game.puzzle, state, CharacterType::Druid).cell == cell(4, 1, 2));

        press({ .left = { true, true } }, 60);
        press({ .cycleHeroPressed = true }, 5);
        for (int step = 0; step < 4; ++step) press({ .right = { true, true } }, 80);
        CHECK(!rules::anyPlayerDead(state));
        CHECK(rules::isAtUnlockedEnd(game.puzzle, state));
    }
}

void testAPressedKeyActsDuringAFall()
{
    TEST("a key that is pressed acts on what is falling, between two layers");
    Game game(boardOf(R"(hero knight
key c  crystal
key d  druid
board
....%
above
%%%.%
above
%%%.d
above
Cc...
)"));
    // The Druid is lower down, so the Druid comes first.
    game.run({ .cycleHeroPressed = true });
    game.run({ .right = { true, true } }, 0.2f);
    game.run({ .right = { true, true } }, 0.2f);
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 4));
    // The crystal is on its way down to the layer of the Druid.
    game.run({ .cycleHeroPressed = true });
    game.run({ .left = { true, true } });
    for (int frame = 0; frame < 100; ++frame) game.run();
    CHECK(game.session.state().movables[0].type == TileType::Tree);
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 3));
}

void testAKeyWaitsForWhatIsFallingPast()
{
    TEST("a spell with nothing to act on waits for as long as things are falling");
    Game game(boardOf(R"(hero knight
key w  witch
@fence {"cell":[3,0,2],"edge":"east"}
board
%%%%.
above
%%%w.
above
%%%:.
above
CR...
)"));
    // Whoever is lower down comes first.
    game.run({ .cycleHeroPressed = true });
    game.run({ .right = { true, true } }, 0.2f);
    game.run({ .right = { true, true } }, 0.2f);
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 4));
    // The crate is not even over the edge yet, two layers above the Witch.
    game.run({ .right = { true, true } });
    game.run({ .cycleHeroPressed = true });
    game.run({ .right = { true, true } });
    for (int frame = 0; frame < 150; ++frame) game.run();
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 2));
    CHECK(heroIn(game.puzzle, game.session.state(), CharacterType::Witch).cell == cell(4, 0, 1));
}

void testTheFirstLayerDoesNotWaitForAKey()
{
    TEST("what goes over an edge falls a layer before a key that is pressed");
    Game game(boardOf(R"(hero knight
key c  crystal
key d  druid
board
%%%%%
above
%%%.%
above
%%%.%
above
Cc..d
)"));
    game.run({ .right = { true, true } }, 0.2f);
    game.run({ .right = { true, true } });
    game.run({ .cycleHeroPressed = true });
    game.run({ .left = { true, true } });
    for (int frame = 0; frame < 150; ++frame) game.run();
    CHECK(game.session.state().movables[0].type == TileType::Crystal);
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 2));
}

void testNobodyCarriesOnOverAGap()
{
    TEST("quick presses take neither a rock nor a hero over a gap");
    Game game(boardOf("hero knight\nboard\n%%%.%%\nabove\nCR....\n"));
    game.run({ .right = { true, true } }, 0.2f);
    game.run({ .right = { true, true } }, 0.15f);
    game.run({ .right = { true, true } });
    for (int frame = 0; frame < 150; ++frame) game.run();
    CHECK(game.session.state().movables[0].cell == cell(3, 0, 1));
    CHECK(game.session.state().players[0].cell == cell(3, 0, 2));

    Game walk(boardOf("hero knight\nboard\n%.%\nabove\nC..\n"));
    walk.run({ .right = { true, true } }, 0.15f);
    walk.run({ .right = { true, true } });
    for (int frame = 0; frame < 150; ++frame) walk.run();
    CHECK(walk.session.state().players[0].cell == cell(1, 0, 1));
}

void testAnEnemyStrikesWhoStandsOnIt()
{
    TEST("an enemy strikes the hero on its head, and a Cleric keeps them both up");
    // The step of Heroes and Depth 15: the goblin under the Knight holds the
    // Cleric over the hole, and then the one beside the Knight does.
    const Puzzle alone = boardOf("hero knight\nboard\n%N%\nabove\nC..\n");
    CHECK(rules::enemyReaches(alone, rules::initialState(alone), cell(1, 0, 1), cell(1, 0, 2)));
    CHECK(after(alone, "R").players[0].dead);
    CHECK(!after(boardOf("hero cleric\nboard\n%N%\nabove\nC..\n"), "R").players[0].dead);

    const Puzzle both = boardOf("hero knight\nkey c  cleric\nboard\n%N..%\nabove\nCc...\n");
    const auto over = after(both, "R");
    CHECK(!rules::anyPlayerDead(over));
    CHECK(heroIn(both, over, CharacterType::Knight).cell == cell(1, 0, 2));
    CHECK(heroIn(both, over, CharacterType::Cleric).cell == cell(2, 0, 2));
    // A floor in between, even a grate, keeps the enemy off.
    const Puzzle grate = boardOf("hero knight\nkey g  grate floor\nboard\n%N%\nabove\n%g%\nabove\nC..\n");
    CHECK(!after(grate, "R").players[0].dead);
}

void testUnitsStandUnderAGrate()
{
    TEST("a grate is a sheet of bars with room for a unit below it");
    // Under it and out on the other side, while the rock on it stays.
    const Puzzle way = boardOf("hero knight\nboard\nC....\nabove\n..:..\nabove\n..R..\n");
    GameState state = after(way, "RR");
    CHECK(state.players[0].cell == cell(2, 0, 1));
    CHECK(rules::settled(way, state).movables[0].cell == cell(2, 0, 3));

    // What stands on the bars is not on the unit below them: it is no load, it
    // does not go along, and it stays there.
    const Puzzle stacked = boardOf(
        "hero knight\nkey r  rock under grate\nboard\nC....\nabove\nr....\nabove\nR....\n");
    state = after(stacked, "R");
    CHECK(state.players[0].cell == cell(1, 0, 1));
    CHECK(!state.players[0].dead);
    CHECK(state.movables[0].cell == cell(1, 0, 2));
    CHECK(state.movables[1].cell == cell(0, 0, 3));
    for (const bool barred : { false, true }) {
        const Puzzle heavy = boardOf("hero paladin\nkey c  thief" + std::string(barred ? " under grate" : "") +
            "\nboard\nC.c..\nabove\n..R..\nabove\n..R..\n");
        CHECK(rules::anyPlayerDead(after(heavy, "R")) != barred);
    }

    // A push in goes, and a fall ends on the bars.
    const Puzzle push = boardOf("hero knight\nboard\nCR:..\n");
    CHECK(after(push, "R").movables[0].cell == cell(2, 0, 1));
    const Puzzle drop = boardOf("hero knight\nkey r  rock under grate\nboard\n%r.\nabove\n%..\nabove\nC..\n");
    CHECK(after(drop, "R").players[0].cell == cell(1, 0, 2));

    // Orange light makes the fall longer, and the bars still end it.
    const Puzzle lit = loadWithBeamPower(boardSketch::parse("hero paladin\nkey o  orange beam emitter west\n"
        "board\n%.%%\nabove\n%:%%\nabove\n%.%o\nabove\nC...\n"), "orange fall");
    CHECK(after(lit, "R").players[0].cell == cell(1, 0, 3));

    // No blow lands through the bars, and one does below them.
    const Puzzle over = boardOf("hero knight\nkey n  enemy under grate\nboard\n%n%\nabove\nC..\n");
    CHECK(!after(over, "R").players[0].dead);
    const Puzzle beside = boardOf("hero knight\nkey n  enemy under grate\nboard\nC.n\n");
    CHECK(after(beside, "R").players[0].dead);
}

void testNothingRisesThroughAGrate()
{
    TEST("a gate that lifts cannot take anything up through a grate");
    const auto drawing = [](std::string_view middle) {
        return "hero knight\nkey g  gate open lifting\nkey " + std::string(middle) +
            "\nboard\nCP...\n..g..\nabove\n.....\n..r..\nabove\n.....\n.....\n";
    };
    for (const bool barred : { false, true }) {
        const Puzzle puzzle = boardOf(drawing(barred ? "r  crystal under grate" : "r  crystal"));
        GameState state = rules::initialState(puzzle);
        // One in the gate, and the other on it.
        state.movables.push_back({ .id = 99, .type = TileType::Rock, .cell = cell(2, 1) });
        state = rules::settled(puzzle, rules::step(puzzle, state, Right));
        const auto& inGate = *std::ranges::find(state.movables, 99u, &GameState::Movable::id);
        CHECK(inGate.dead == barred);
        CHECK(state.movables[0].cell == cell(2, 1, barred ? 2 : 3));
    }
}

void testPinkLightTakesWhatAMirrorPutsDown()
{
    TEST("pink light that goes up takes what an upward mirror puts into it, and whoever walks there");
    const auto lit = [](std::string_view drawing) {
        return loadWithBeamPower(boardSketch::parse(drawing), "lit mirror");
    };
    // The step of Vertical Endpoints 1: the hero comes out over the mirror on
    // their side, and that short fall sends them down the light to the lamp.
    const std::string_view room =
        "hero paladin\nkey m  magic mirror up east\nkey p  pink beam emitter west\nboard\n.mC...p\nabove\n.......\n";
    const Puzzle puzzle = lit(room);
    GameState state = after(puzzle, "A");
    CHECK(state.players[0].cell == cell(5, 0, 1));
    CHECK(!state.players[0].tumbling);
    // The image is over the mirror, whatever becomes of the hero after it.
    const auto preview = rules::previewMirrorActivation(puzzle, rules::initialState(puzzle));
    CHECK(preview && preview->entities[0].destination == cell(1, 0, 2));
    CHECK(preview && preview->after.players[0].cell == cell(5, 0, 1));

    // With something at the other end they stay until it is gone.
    std::string full(room);
    full.replace(full.find(".p\nabove"), 2, "Rp");
    const Puzzle blocked = lit(full);
    state = after(blocked, "A");
    CHECK(state.players[0].cell == cell(1, 0, 2));
    CHECK(!state.players[0].tumbling);
    std::ranges::find(state.movables, TileType::Rock, &GameState::Movable::type)->dead = true;
    CHECK(rules::settled(blocked, state).players[0].cell == cell(5, 0, 1));

    // Whoever walks onto the mirror goes the same way, without a fall.
    const Puzzle walk = lit("hero paladin\nkey m  magic mirror up east\nkey p  pink beam emitter west\nboard\n"
                            "%m....p\nabove\nC......\n");
    CHECK(after(walk, "R").players[0].cell == cell(5, 0, 1));

    // A crystal goes the same way.
    const Puzzle crystal = lit("hero paladin\nkey m  magic mirror up east\nkey c  crystal\n"
                               "key p  pink beam emitter west\nboard\n.mc...p\n..C....\nabove\n.......\n.......\n");
    CHECK(after(crystal, "A").movables[1].cell == cell(5, 0, 1));
}

void testASwapIntoPinkLightTakesTwoSteps()
{
    TEST("a hero is seen over the mirror before the light takes them along, and can be saved there");
    Game game(loadWithBeamPower(boardSketch::parse(
        "hero paladin\nkey m  magic mirror up east\nkey p  pink beam emitter west\nboard\n.mC...p\nabove\n.......\n"),
        "lit mirror"));
    const GameState start = game.session.state();
    const auto shown = [&] { return game.presentation.players()[0].motion.renderPosition; };
    float overMirror = 0.0f;
    std::optional<decltype(game.session.snapshot())> saved;
    game.run({ .interactPressed = true });
    for (float seconds = 0.0f; seconds < 2.0f; seconds += 0.01f) {
        const Vec3 position = shown();
        const bool mirror = position == Vec3 { 1.0f, 0.0f, 2.0f };
        CHECK(mirror || position == (Vec3 { 5.0f, 0.0f, 1.0f }));
        if (mirror) overMirror += 0.01f;
        if (!saved && game.session.state().players[0].tumbling) saved = game.session.snapshot();
        game.run();
    }
    CHECK(overMirror > 0.15f && overMirror < 0.3f);
    CHECK(game.session.state().players[0].cell == cell(5, 0, 1));
    game.run({ .undoPressed = true }, 1.0f);
    CHECK(game.session.state() == start);

    CHECK(saved.has_value());
    if (!saved) return;
    GameplaySession restored;
    CHECK(restored.restore(game.puzzle, *saved));
    GameplayPresentation presentation;
    presentation.resetEntities(restored.state());
    (void)GameplayLoop::update(game.puzzle, restored, presentation, {}, 2.0f, true);
    CHECK(restored.state().players[0].cell == cell(5, 0, 1));
}

void testTheImageOfAMirrorIsWhereItComesOut()
{
    TEST("the image in an upward mirror is as high as the beam goes, not where the hero lands");
    const Puzzle puzzle = boardOf(
        "hero paladin\nkey m  magic mirror up east\nboard\n.m.C..\nabove\n......\nabove\n......\nabove\n......\n");
    const auto preview = rules::previewMirrorActivation(puzzle, rules::initialState(puzzle));
    CHECK(preview && preview->entities[0].destination == cell(1, 0, 3));
    CHECK(preview && preview->entities[0].destination == preview->entities[0].beamSegments.back().to);
    CHECK(preview && preview->after.players[0].cell == cell(1, 0, 2));
    CHECK(preview && !preview->entities[0].fallen);
}

void testAReflectionIsTurnedAsInTheMirror()
{
    TEST("a vertical mirror lays its image on its side, with the head toward where it came from");
    const std::string_view above = "\nabove\n.....\n.....\n.....\n";
    const auto axesIn = [&](std::string_view mirror, std::string_view board) {
        const std::string drawing = "hero knight\nkey m  magic mirror " + std::string(mirror) + "\nboard\n" +
            std::string(board) + std::string(above);
        const Puzzle puzzle = boardOf(drawing);
        const auto preview = rules::previewMirrorActivation(puzzle, rules::initialState(puzzle));
        CHECK(preview.has_value());
        return preview ? preview->entities[0] : rules::MirrorEntityPreview {};
    };
    CHECK(axesIn("up east", ".....\n.mC..\n.....").axes[2] == cell(1, 0, 0));
    CHECK(axesIn("up west", ".....\n..Cm.\n.....").axes[2] == cell(-1, 0, 0));
    CHECK(axesIn("up north", "..C..\n..m..\n.....").axes[2] == cell(0, -1, 0));
    CHECK(axesIn("up south", ".....\n..m..\n..C..").axes[2] == cell(0, 1, 0));
    const auto level = axesIn("south-east", ".....\n.mC..\n.....");
    CHECK(level.axes[2] == cell(0, 0, 1) && !level.overturned());

    // Down, the feet are toward where it came from.
    const Puzzle down = boardOf("hero knight\nkey m  magic mirror down east\nkey g  grate floor\nboard\n...%%\nabove\n"
                                "..g%%\nabove\n..m.C\nabove\n.....\n");
    const auto preview = rules::previewMirrorActivation(down, rules::initialState(down));
    CHECK(preview && preview->entities[0].overturned());
    CHECK(preview && preview->entities[0].axes[2] == cell(-1, 0, 0));
}

constexpr std::string_view upwardMirror =
    "hero knight\nkey m  magic mirror up east\nboard\n.....\n.mC..\n.....\n"
    "above\n.....\n.....\n.....\nabove\n.....\n.....\n.....\n";

void testAHeroGetsUpAfterAVerticalMirror()
{
    TEST("a hero lies as the image did, then gets up, waits for nothing, and undo lays it down again");
    Game game(boardOf(upwardMirror));
    const auto pose = [&] { return game.presentation.players()[0].motion.overturned; };
    CHECK(!pose());
    game.run({ .interactPressed = true });
    CHECK(pose() && pose()->risen() == 0.0f);
    CHECK(pose() && pose()->axes[2] == cell(1, 0, 0));
    float seconds = 0.0f;
    float risen = 0.0f;
    for (; pose() && seconds < 2.0f; seconds += 0.01f) {
        CHECK(pose()->risen() >= risen);
        risen = pose()->risen();
        game.run();
    }
    CHECK(seconds > 0.25f && seconds < 0.35f);
    CHECK(risen > 0.9f);

    // Backwards it lies again when it leaves.
    const GameState start = rules::initialState(game.puzzle);
    game.run({ .undoPressed = true });
    float lowest = 1.0f;
    for (int frame = 0; frame < 100 && game.session.moving(); ++frame) {
        if (pose()) lowest = std::min(lowest, pose()->risen());
        game.run();
    }
    CHECK(lowest < 0.1f);
    CHECK(!pose());
    CHECK(game.session.state() == start);

    // A key that is pressed meanwhile is taken as soon as the short fall is over.
    Game walk(boardOf(upwardMirror));
    walk.run({ .interactPressed = true });
    while (walk.session.moving() || rules::anythingFalls(walk.puzzle, walk.session.state())) walk.run();
    CHECK(walk.presentation.players()[0].motion.overturned.has_value());
    const float busy = walk.secondsFor({ .right = { true, true } });
    CHECK(walk.session.state().players[0].cell.x == 2);
    CHECK(!walk.presentation.players()[0].motion.overturned);
    Game rested(boardOf(upwardMirror));
    rested.run({ .interactPressed = true });
    for (int frame = 0; frame < 100; ++frame) rested.run();
    CHECK(std::abs(busy - rested.secondsFor({ .right = { true, true } })) < 0.005f);
}

void testAHeroThatAMirrorMakesLiesToo()
{
    TEST("a hero that did not exist before the swap comes out lying as well");
    Game game(boardOf("hero knight\nkey m  magic mirror up east\nkey n  magic mirror up west\nboard\n.mCn.\n"
                      "above\n.....\nabove\n.....\n"));
    game.run({ .interactPressed = true });
    CHECK(game.session.state().players.size() == 2);
    const auto& heroes = game.presentation.players();
    CHECK(heroes.size() == 2);
    for (const auto& hero : heroes) {
        CHECK(hero.motion.overturned.has_value());
        const int side = hero.motion.renderPosition.x < 2.0f ? 1 : -1;
        CHECK(hero.motion.overturned && hero.motion.overturned->axes[2] == cell(side, 0, 0));
    }
}

void testRootsEncloseWhatIsUnderATree()
{
    TEST("the roots of a tree over a grate enclose the cells below it");
    const std::string pit = R"(hero druid
key g  grate floor
key c  crystal
key k  knight
board
..N..
above
.....
above
%%g%%
above
C.c..
)";
    const Puzzle puzzle = boardOf(pit);
    GameState state = rules::initialState(puzzle);
    CHECK(!rules::treeRootedIn(puzzle, state, cell(2, 0, 1)));
    CHECK(rules::enemyReaches(puzzle, state, cell(2, 0, 1), cell(1, 0, 1)));
    state = after(puzzle, "RR");
    CHECK(state.movables[0].type == TileType::Tree);
    CHECK(rules::treeRootDepth(puzzle, state, cell(2, 0, 4)) == 3);
    for (int z = 1; z < 4; ++z) {
        CHECK(rules::treeRootedIn(puzzle, state, cell(2, 0, z)) == cell(2, 0, 4));
    }
    CHECK(!rules::treeRootedIn(puzzle, state, cell(2, 0, 4)));
    CHECK(!rules::treeRootedIn(puzzle, state, cell(1, 0, 1)));
    CHECK(!rules::enemyReaches(puzzle, state, cell(2, 0, 1), cell(1, 0, 1)));
    // They go when the tree turns back into a crystal.
    state = after(puzzle, "RRR");
    CHECK(state.movables[0].type == TileType::Crystal);
    CHECK(rules::enemyReaches(puzzle, state, cell(2, 0, 1), cell(1, 0, 1)));

    // Nobody walks past the enemy, or into it, while the tree stands.
    const Puzzle walk = boardOf(R"(hero knight
key t  tree
board
C....
..N..
.....
above
%....
%%t%%
.....
)");
    state = after(walk, "RRRR");
    CHECK(!state.players[0].dead && state.players[0].cell == cell(4, 0));
    state = after(walk, "RRD");
    CHECK(!state.players[0].dead && state.players[0].cell == cell(2, 0));
    CHECK(state.enemies[0].cell == cell(2, 1));
    // A Druid touches the tree by its roots.
    const Puzzle touch = boardOf("hero druid\nkey t  tree\nboard\n.C.\nabove\n...\nabove\n..t\n");
    state = after(touch, "R");
    CHECK(state.players[0].cell == cell(1, 0));
    CHECK(state.movables[0].type == TileType::Crystal && state.movables[0].cell == cell(2, 0));
    // A tree on the ground has no roots to show.
    CHECK(rules::treeRootDepth(walk, state, cell(2, 1, 1)) == 0);
}

void testATurretTurnsWithTheBard()
{
    TEST("a turret that the Bard leads faces the way it goes, and one that is shoved does not turn");
    const Puzzle led = boardOf("hero bard\nkey t  turret east\nboard\nC.t..\n.....\n.....\n");
    const auto down = after(led, "D");
    CHECK(down.movables[0].cell == cell(2, 1));
    CHECK(rules::turretDirection(down.movables[0]) == Down);
    const Puzzle shoved = boardOf("hero knight\nkey t  turret east\nboard\nC....\nt....\n.....\n");
    const auto pushed = after(shoved, "D");
    CHECK(pushed.movables[0].cell == cell(0, 2));
    CHECK(rules::turretDirection(pushed.movables[0]) == Right);
}

void testWhatFallsTogetherStaysLevelInASwap()
{
    TEST("what falls together stays level while a Witch swaps in the air");
    Game game(boardOf(R"(hero knight
key g  gate
key w  witch
key c  crystal
board
.......
above
%%%....
above
%%%.ggg
above
CP..wcc
)"));
    game.run({ .right = { true, true } }, 0.21f);
    CHECK(rules::anythingFalls(game.puzzle, game.session.state()));
    game.run({ .cycleHeroPressed = true });
    game.run({ .right = { true, true } });
    const auto& state = game.session.state();
    for (int frame = 0; frame < 200; ++frame) {
        game.run();
        const auto& witch = heroIn(game.puzzle, state, CharacterType::Witch);
        CHECK(witch.cell.z == state.movables[0].cell.z);
        CHECK(witch.cell.z == state.movables[1].cell.z);
    }
    CHECK(heroIn(game.puzzle, state, CharacterType::Witch).cell == cell(5, 0));
    CHECK(state.movables[0].cell == cell(4, 0));
    CHECK(state.movables[1].cell == cell(6, 0));
}

void testAnEnemyGateCanCountOnePartOfTheBoard()
{
    TEST("an enemy gate with an area counts the enemies there");
    Puzzle::Definition definition {
        .layers = { { "......." }, { "C.....N" } },
        .gates = { { .cell = cell(3, 0), .enemyGate = true } },
    };
    definition.layers[1][0][3] = tileTypeToChar(TileType::EnemyGate);
    const Puzzle whole = Puzzle::loadFromDefinition(definition, "whole board");
    CHECK(!rules::isGateOpen(whole, rules::initialState(whole), whole.gates()[0]));
    definition.gates[0].enemyArea = Puzzle::Gate::Area { { 0, 0 }, { 2, 0 } };
    const Puzzle room = Puzzle::loadFromDefinition(definition, "one room");
    CHECK(rules::isGateOpen(room, rules::initialState(room), room.gates()[0]));
}

void testAPlateUnderWaterIsPressedByWhatSinks()
{
    TEST("a plate under water is pressed by what sinks onto it");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "..W..." }, { "CR   G" } },
        .gates = { { .cell = cell(5, 0), .pressurePlates = { cell(2, 0, 0) } } },
        .plates = { { .cell = cell(2, 0, 0), .tile = TileType::PressurePlate } },
    }, "plate under water");
    CHECK(!rules::isGateOpen(puzzle, rules::initialState(puzzle), puzzle.gates()[0]));
    const auto sunk = after(puzzle, "R");
    CHECK(sunk.movables[0].fallen);
    CHECK(rules::isGateOpen(puzzle, sunk, puzzle.gates()[0]));
}

void testALampThatShinesUp()
{
    TEST("a lamp can shine straight up");
    const Puzzle puzzle = loadWithBeamPower(boardSketch::parse(R"(key u  green beam emitter up
board
..u..
above
.C.%.
above
.....
)"), "lamp");
    const auto trace = rules::traceBeams(puzzle, rules::initialState(puzzle));
    CHECK(!trace.segments.empty());
    if (trace.segments.empty()) return;
    CHECK(trace.segments[0].from == cell(2, 0, 1));
    CHECK(trace.segments[0].direction == rules::LightDirection(GridPosition3 { 0, 0, 1 }));
}

void testALampThatShinesDown()
{
    TEST("a lamp can shine straight down");
    // It stands on a grate, and its light goes down through the bars.
    const Puzzle puzzle = loadWithBeamPower(boardSketch::parse(R"(key d  green beam emitter down
key f  grate floor
board
.....
above
C....
above
..f..
above
..d..
)"), "lamp down");
    const auto trace = rules::traceBeams(puzzle, rules::initialState(puzzle));
    CHECK(!trace.segments.empty());
    for (const auto& segment : trace.segments)
        CHECK(segment.direction == rules::LightDirection(GridPosition3 { 0, 0, -1 }));
    CHECK(rules::beamLights(trace, cell(2, 0, 1), BeamColor::Green));
    CHECK(!rules::beamLights(trace, cell(2, 0, 4), BeamColor::Green));
}

void testACrystalMagicMirrorIsReflectedAndLit()
{
    TEST("a magic mirror in crystal is reflected by others, and light has its power on it");
    constexpr std::string_view power = "key r  gem on gem receiver\n";
    const auto lit = [&](std::string_view drawing) { return boardOf(std::string(power) + std::string(drawing)); };
    const auto facing = [](const GameState::Movable& mirror) {
        return rotateTileType(mirror.type, mirror.quarterTurns);
    };

    // Seen from behind, it goes to its image and turns as that does.
    const Puzzle pair = boardOf("key m  magic mirror south-west\nkey c  crystal magic mirror south-east\n"
                                "board\n......m\n.......\n.......\n......c\n.C.....\n");
    const auto thrown = after(pair, "A");
    CHECK(thrown.movables[0].cell == cell(6, 0));
    CHECK(thrown.movables[1].cell == cell(3, 0));
    CHECK(facing(thrown.movables[1]) == TileType::CrystalMagicMirrorNorthWest);

    // One that is nearer keeps a hero from being seen through the other face.
    const Puzzle nearer = boardOf("key m  magic mirror south-west\nkey c  crystal magic mirror south-east\n"
                                  "board\n...C..m\n.......\n......c\n.......\n");
    const auto nearest = after(nearer, "A");
    CHECK(nearest.players[0].cell == cell(3, 0));
    CHECK(nearest.movables[1].cell == cell(4, 0));

    // Two that face each other see nobody.
    const Puzzle facingPair = boardOf("key a  crystal magic mirror south-west\nkey b  crystal magic mirror north-east\n"
                                      "board\n...a...\n.......\n...b...\nC......\n");
    const auto still = after(facingPair, "A");
    CHECK(still.movables[0].cell == cell(3, 0));
    CHECK(still.movables[1].cell == cell(3, 2));

    // Orange light on its back makes it go two tiles for a push. The light it
    // turns has no power on it, and none at all has power on a plain one.
    const auto pushed = [&](std::string_view kind, std::string_view way) {
        const Puzzle board = lit("hero paladin\nkey o  orange beam emitter east\nkey c  " + std::string(kind) +
            " mirror " + std::string(way) + "\nboard\n......r.\n........\no.C.c...\n........\n........\n");
        return after(board, "R").movables.back().cell;
    };
    CHECK(pushed("crystal magic", "north-east") == cell(6, 2));
    CHECK(pushed("crystal magic", "north-west") == cell(5, 2));
    CHECK(pushed("magic", "north-east") == cell(5, 2));

    // Green light on its back lets it into the rock behind it, and on.
    const Puzzle rock = lit("hero paladin\nkey g  green beam emitter west\nkey c  crystal magic mirror south-west\n"
                            "board\n.###.cC..g\n.........r\n");
    CHECK(after(rock, "LL").movables[0].cell == cell(3, 0));
    const auto through = after(rock, "LLLL");
    CHECK(through.movables[0].cell == cell(1, 0));
    CHECK(through.players[0].cell == cell(2, 0));
}

void testThePrismPaintsTheLampAhead()
{
    TEST("a Prism takes the lamp ahead from red to green, yellow and orange, and round");
    for (const bool crystal : { false, true }) {
        const std::string kind = crystal ? "crystal beam emitter" : "beam emitter";
        for (const std::string facing : { "north", "up", "down" }) {
            if (crystal && facing == "down") continue; // There is no such lamp.
            const Puzzle puzzle = loadWithBeamPower(boardSketch::parse("key r  red " + kind + " " + facing +
                "\nkey p  prism\nboard\n......\nCp.r..\n......\n"), "prism");
            const auto before = after(puzzle, "R");
            CHECK(before.collectedPowerups.size() == 1);
            CHECK(before.players[0].abilityGrants.flags == static_cast<uint16_t>(CharacterAbility::Prism));
            // Nothing is in front yet.
            CHECK(!rules::activate(puzzle, before));
            auto state = after(puzzle, "RR");
            const auto lamp = state.movables[0];
            for (const BeamColor color : { BeamColor::Green, BeamColor::Yellow, BeamColor::Orange, BeamColor::Red }) {
                const auto next = rules::activate(puzzle, state);
                CHECK(next.has_value());
                if (!next) return;
                state = *next;
                CHECK(beamColorForTile(state.movables[0].type) == color);
                // Nothing else about it changes.
                auto same = state.movables[0];
                same.type = lamp.type;
                CHECK(same == lamp);
            }
        }
    }
    // Blue and pink are not in the round, and the light has to be in front.
    for (const std::string color : { "blue", "pink" }) {
        const Puzzle puzzle = loadWithBeamPower(boardSketch::parse("key r  " + color +
            " beam emitter north\nkey p  prism\nboard\n......\nCp.r..\n......\n"), "prism");
        CHECK(!rules::activate(puzzle, after(puzzle, "RR")));
    }

    // With Force Push it is one action: the lamp flies off in its new color.
    const Puzzle both = loadWithBeamPower(boardSketch::parse(
        "key r  red beam emitter north\nkey p  prism\nkey f  force push\nboard\n......\nCpfr..\n......\n"), "both");
    const auto pushed = rules::activate(both, after(both, "RR"));
    CHECK(pushed.has_value());
    CHECK(pushed && pushed->movables[0].cell == cell(4, 1));
    CHECK(pushed && beamColorForTile(pushed->movables[0].type) == BeamColor::Green);
}

void testACrystalLampIsACrystalThatShines()
{
    TEST("a lamp in crystal is organic, and is never in its own light");
    constexpr std::string_view power = "key r  gem on gem receiver\n";
    const auto lit = [&](std::string_view drawing) { return boardOf(std::string(power) + std::string(drawing)); };
    const TileType greenEast = beamEmitterTile(BeamColor::Green, 1, true);

    // The Bard takes it along, but not a plain one. It keeps its direction.
    const Puzzle bard = lit("hero bard\nkey c  green crystal beam emitter east\nkey p  green beam emitter east\n"
                            "board\n......\n.cC...\n..p...\n.....r\n");
    const auto led = after(bard, "U");
    CHECK(rules::initialState(bard).movables[0].type == greenEast);
    CHECK(led.movables[0].cell == cell(1, 0));
    CHECK(led.movables[1].cell == cell(2, 2));
    CHECK(rules::beamEmitterDirection(led.movables[0]) == Right);

    // Other light passes through it.
    const Puzzle row = lit("key o  orange beam emitter east\nkey c  green crystal beam emitter north\n"
                           "board\n......\no.c...\n......\nC....r\n");
    const auto rowTrace = rules::traceBeams(row, rules::initialState(row));
    CHECK(rules::beamLights(rowTrace, cell(2, 1), BeamColor::Orange));
    CHECK(rules::beamLights(rowTrace, cell(5, 1), BeamColor::Orange));

    // It goes two tiles for a push in the orange light of another lamp, and
    // one in its own.
    const Puzzle lent = lit("hero knight\nkey o  orange beam emitter south\nkey c  orange crystal beam emitter east\n"
                            "board\n.o....\nCc....\n......\n.....r\n");
    CHECK(after(lent, "R").movables[1].cell == cell(3, 1));
    const Puzzle own = lit("hero knight\nkey c  orange crystal beam emitter east\n"
                           "board\n......\nCc....\n......\n.....r\n");
    CHECK(after(own, "R").movables[0].cell == cell(2, 1));

    // Its light comes back to it round four mirrors, and ends there.
    const Puzzle round = lit("key a  plain mirror north-east\nkey b  plain mirror south-east\n"
                             "key c  plain mirror south-west\nkey d  plain mirror north-west\n"
                             "key e  green crystal beam emitter west\n"
                             "board\nb.c..\n.....\naed..\n.....\nC...r\n");
    const auto ring = rules::initialState(round);
    const auto ringTrace = rules::traceBeams(round, ring);
    CHECK(!ringTrace.segments.empty() && ringTrace.segments.back().to == cell(1, 2));
    CHECK(!ringTrace.segments.empty() && ringTrace.segments.back().end == rules::BeamEnd::Blocked);
    CHECK(!rules::beamLights(ringTrace, cell(1, 2), BeamColor::Green));

    // A magic mirror reflects it, and turns the way it shines.
    const Puzzle mirror = lit("hero paladin\nkey c  green crystal beam emitter east\nkey m  magic mirror south-east\n"
                              "board\nm..c..\n......\n......\n......\n.C...r\n");
    const auto reflected = after(mirror, "A");
    CHECK(reflected.movables[1].type == greenEast);
    CHECK(reflected.movables[1].cell == cell(0, 3));
    CHECK(rules::beamEmitterDirection(reflected.movables[1]) == Down);

    // The Druid makes a tree of it, and the same lamp of the tree.
    const Puzzle druid = lit("hero druid\nkey c  green crystal beam emitter east\nboard\nCc...\n....r\n");
    const auto tree = after(druid, "R");
    CHECK(tree.movables[0].type == TileType::Tree);
    CHECK(rules::traceBeams(druid, tree).segments.empty());
    CHECK(after(druid, "RR").movables[0].type == greenEast);

    // Files keep it, both kinds of it.
    const auto definition = boardSketch::parse("key c  pink crystal beam emitter west\nkey u  red crystal beam emitter up\n"
                                               "board\nCc.u\n");
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(std::ranges::count(lines, R"(@beam {"cell":[1,0,1],"color":"pink","crystal":true})") == 1);
    CHECK(std::ranges::count(lines, R"(@beam {"cell":[3,0,1],"color":"red","crystal":true,"facing":"up"})") == 1);
    CHECK(Puzzle::parseDefinition(lines, "round trip").layers == definition.layers);
}

void testActivateBringsSomeoneIntoTheLineOfATurret()
{
    TEST("a turret answers to who Activate brings into its line");
    const Puzzle puzzle = Puzzle::loadFromDefinition({
        .layers = { { "......" }, { "   C=." }, { "     ." }, { "     w" } },
        .elevators = { { .cell = cell(4, 0), .levels = { 1, 3 } } },
    }, "a ride into the line");
    const GameState aboard = after(puzzle, "R");
    CHECK(!aboard.players[0].dead && aboard.elevators[0].cell == cell(4, 0));
    const auto ride = rules::previewActivation(puzzle, aboard);
    CHECK(ride.has_value());
    if (!ride) return;
    CHECK(ride->after.players[0].dead);
    CHECK(ride->turretShots.size() == 1);
}

void testAnEnemyInTheAirDoesNotStrike()
{
    TEST("an enemy that lost its footing does not strike, and crushes what it lands on");
    const Puzzle puzzle = boardOf(R"(hero knight
board
.....
.....
above
%%...
%%...
above
CN...
..R..
)");
    // The rock below is out of the way of this one.
    GameState state = rules::initialState(puzzle);
    state.enemies[0].cell = cell(2, 0, 3);
    state.players[0].cell = cell(1, 0, 3);
    const GameState landed = rules::settled(puzzle, rules::step(puzzle, state));
    CHECK(!landed.players[0].dead);
    CHECK(landed.enemies[0].cell == cell(2, 0, 1));
}

void testWhoStartsUnderFireStartsDead()
{
    TEST("a hero who starts in the line of a turret starts dead, and one beside an enemy does not");
    const auto deadHeroes = [](std::string_view drawing) {
        const auto state = rules::initialState(boardOf(drawing));
        return std::ranges::count(state.players, true, &GameState::Player::dead);
    };
    CHECK(deadHeroes("hero bard\nkey t  turret east\nboard\nt..C.\n") == 1);
    // Looking elsewhere, or with a rock or a closed gate in between.
    CHECK(deadHeroes("hero bard\nkey t  turret west\nboard\nt..C.\n") == 0);
    CHECK(deadHeroes("hero bard\nkey t  turret east\nboard\nt.RC.\n") == 0);
    CHECK(deadHeroes("hero bard\nkey t  turret east\nkey g  gate cyan\nkey p  plate cyan\n"
        "board\nt.gC.\n....p\n") == 0);
    // The line turns at a mirror.
    CHECK(deadHeroes("hero bard\nkey t  turret east\nkey m  mirror south-west\n"
        "board\nt..m\n....\n...C\n") == 1);
    // Fire does not hurt a Cleric, nor whoever stands beside one.
    CHECK(deadHeroes("hero cleric\nkey t  turret east\nboard\nt..C.\n") == 0);
    CHECK(deadHeroes("hero bard\nkey t  turret east\nkey h  cleric\nboard\nt..C.\n...h.\n") == 0);
    CHECK(deadHeroes("hero bard\nboard\n.NC.\n") == 0);
    // An enemy in the line is hit as well.
    CHECK(rules::initialState(boardOf("hero bard\nkey t  turret east\nboard\nt..N.\nC....\n")).enemies[0].dead);

    Game game(boardOf("hero bard\nkey t  turret east\nboard\nt..C.\n"));
    game.run({ .right = { true, true } }, 0.2f);
    CHECK(game.session.state().players[0].cell == cell(3, 0));
}

void testASwapGoesTheWayTheWitchLooks()
{
    TEST("a Witch and what she sees in a mirror go round by the mirror, and back on undo");
    const auto play = [](std::string_view drawing, auto&& onTheWay) {
        Game game(boardOf(drawing));
        const auto witchStart = game.session.state().players[0].cell;
        const auto seen = game.session.state().movables.back().cell;
        for (const bool undo : { false, true }) {
            GameplayLoop::InputFrame input;
            (undo ? input.undoPressed : input.right.pressed) = true;
            int frames = 0;
            do {
                game.run(input, 0.004f);
                input = {};
                const Vec3 witch = game.presentation.players()[0].motion.renderPosition;
                const Vec3 other = game.presentation.movables().back().renderPosition;
                CHECK_MESSAGE(onTheWay(witch), "the Witch leaves the line of sight");
                CHECK_MESSAGE(onTheWay(other), "what she sees leaves the line of sight");
                ++frames;
            } while (game.session.moving() && frames < 1000);
            CHECK(frames > 10);
            CHECK(game.session.state().players[0].cell == (undo ? witchStart : seen));
            CHECK(game.session.state().movables.back().cell == (undo ? seen : witchStart));
        }
    };
    const auto at = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    // Test-Witch-Mirror.
    play(R"(hero witch
key m  mirror south-west
key c  crystal
board
C.__m
____.
____.
____c
___E.
)", [&](Vec3 p) { return at(p.z, 1.0f) && (at(p.y, 0.0f) || at(p.x, 4.0f)); });
    // Two mirrors.
    play(R"(hero witch
key m  mirror south-west
key n  mirror north-east
key c  crystal
board
C.m...
......
..n..c
)", [&](Vec3 p) {
        return at(p.z, 1.0f) && ((at(p.y, 0.0f) && p.x < 2.01f) || at(p.x, 2.0f) ||
            (at(p.y, 2.0f) && p.x > 1.99f));
    });
}

void testHeroesThatMoveAsOne()
{
    TEST("two heroes of a kind that are linked take every step together, and become one on one tile");
    const Puzzle puzzle = boardOf("hero paladin\nkey a  paladin blue\nboard\na...\n....\na.#E\n");
    const GameState start = rules::initialState(puzzle);
    CHECK(start.players.size() == 2 && start.players[0].id != start.players[1].id);
    CHECK(rules::playerControllerId(start, 0) == rules::playerControllerId(start, 1));

    Game game(boardOf("hero paladin\nkey a  paladin blue\nkey b  thief\nboard\na...b\n.....\na.#E.\n"));
    const EntityId first = game.session.activeHeroController();
    game.run({ .right = { .pressed = true } }, 0.25f);
    CHECK(game.session.state().players[0].cell == cell(1, 0));
    CHECK(game.session.state().players[2].cell == cell(1, 2));
    // One presses on, and the wall holds the other.
    game.run({ .right = { .pressed = true } }, 0.25f);
    CHECK(game.session.state().players[0].cell == cell(2, 0));
    CHECK(game.session.state().players[2].cell == cell(1, 2));
    // The two are one stop on the way round the heroes.
    game.session.cycleActiveHero();
    CHECK(game.session.activeHeroController() != first);
    game.session.cycleActiveHero();
    CHECK(game.session.activeHeroController() == first);
    GameplaySession restored;
    CHECK(restored.restore(game.puzzle, game.session.snapshot()));
    game.run({ .undoPressed = true }, 0.6f);
    CHECK(game.session.state().players[0].cell == cell(1, 0));

    // Without the link each has its own key presses.
    const GameState apart = rules::initialState(boardOf("board\nC..\nC..\n"));
    CHECK(rules::playerControllerId(apart, 0) != rules::playerControllerId(apart, 1));
    // Only heroes of one kind, and no objects among them.
    for (const std::string_view wrong : { "key a  paladin blue\nkey b  thief blue\nboard\na.b\n",
             "key a  paladin blue\nkey b  rock blue\nboard\na.b\n" }) {
        bool refused = false;
        try { (void)boardOf(wrong); } catch (const std::exception&) { refused = true; }
        CHECK(refused);
    }
}

void testAPushFailsWhenAHeroStepsOffInTheSameMoment()
{
    TEST("what one of two heroes walks off is not pushed by the other in the same moment");
    // One Paladin stands on the rock, the other beside it, and both go right.
    const Puzzle puzzle = boardOf("hero paladin\nkey a  paladin blue\nboard\naR..\nabove\n.a..\n");
    GameState state = rules::initialState(puzzle);
    state = rules::scopedStep(puzzle, state, Right, {},
        { .actors = { state.players[0].id, state.players[1].id } });
    CHECK(state.movables[0].cell == cell(1, 0));
    CHECK(rules::liveUnitAt(state, cell(0, 0)).has_value());
}

void testAThiefCatchesWhatSlidesPast()
{
    TEST("a Thief drags a stone out of its slide when the key is pressed as it comes");
    enum class Key { None, Pressed, Held };
    // Presses the Thief's key when the stone is this far along its row.
    const auto play = [](Key key, float pressAt, float frame, const auto& finish) {
        Game game(boardOf("hero knight\nkey r  round rock\nkey t  thief\nboard\n"
            "Cr=====.#\n===t=====\n===.=====\n===.=====\n"));
        const auto thief = [&] { return heroIn(game.puzzle, game.session.state(), CharacterType::Thief); };
        game.run({ .right = { true, true } }, frame);
        while (rules::playerControllerId(game.session.state(), 0) != thief().controller &&
            game.session.activeHeroController() != thief().controller) game.session.cycleActiveHero();
        bool pressed = false;
        float last = 1.0f;
        for (int step = 0; step < 4000; ++step) {
            const float x = game.presentation.movables()[0].renderPosition.x;
            // Never back, and never a jump.
            CHECK(x >= last - 0.001f);
            CHECK(x - last <= 0.35f);
            last = std::max(last, x);
            GameplayLoop::InputFrame input;
            if (key != Key::None && !pressed && x >= pressAt) {
                input.down = { key == Key::Pressed, true };
                pressed = true;
            }
            game.run(input, frame);
            if (pressed && !game.session.moving()) break;
            if (key == Key::None && step > 0 && !game.session.moving()) break;
        }
        finish(game);
    };
    const auto cells = [](const Game& game) {
        const auto& state = game.session.state();
        return std::pair { heroIn(game.puzzle, state, CharacterType::Thief).cell, state.movables[0].cell };
    };
    const auto left = std::pair { cell(3, 1), cell(7, 0) };
    const auto alone = std::pair { cell(3, 2), cell(7, 0) };
    const auto caught = std::pair { cell(3, 2), cell(3, 1) };
    play(Key::None, 0.0f, 0.004f, [&](const Game& game) { CHECK(cells(game) == left); });
    for (const float frame : { 0.004f, 0.001f }) {
        // On its way into the tile behind the Thief.
        for (const float at : { 2.1f, 2.5f, 2.9f }) {
            play(Key::Pressed, at, frame, [&](Game& game) {
                CHECK(cells(game) == caught);
                CHECK(!game.session.state().movables[0].sliding);
                GameplaySession restored;
                CHECK(restored.restore(game.puzzle, game.session.snapshot()));
                // One undo for each key.
                game.run({ .undoPressed = true }, 0.6f);
                CHECK(heroIn(game.puzzle, game.session.state(), CharacterType::Thief).cell == cell(3, 1));
                CHECK(game.session.state().movables[0].cell == cell(3, 0));
                CHECK(restored.restore(game.puzzle, game.session.snapshot()));
                game.run({ .undoPressed = true }, 0.6f);
                CHECK(game.session.state() == rules::initialState(game.puzzle));
            });
        }
        // Too early, too late, and only held.
        play(Key::Pressed, 1.6f, frame, [&](const Game& game) { CHECK(cells(game) == alone); });
        play(Key::Pressed, 3.4f, frame, [&](const Game& game) { CHECK(cells(game) == alone); });
        play(Key::Held, 2.5f, frame, [&](const Game& game) { CHECK(cells(game) == alone); });
    }
    // The undone catch goes on when somebody acts.
    play(Key::Pressed, 2.5f, 0.004f, [&](Game& game) {
        game.run({ .undoPressed = true }, 0.6f);
        CHECK(!game.session.moving());
        (void)game.secondsFor({ .left = { true, true } });
        (void)game.secondsFor({ .down = { true, true } });
        CHECK(game.session.state().movables[0].cell == cell(3, 1) ||
            game.session.state().movables[0].cell == cell(7, 0));
    });
}

void testWhatIsLeftOfACaughtSlideGoesOn()
{
    TEST("the other stones of a slide go on without a stop when one of them is caught");
    Game game(boardOf("hero knight\nkey k  knight blue\nkey r  round rock\nkey t  thief\nboard\n"
        "kr=====.#\n===t=====\n===.=====\nkr=====.#\n"));
    const auto thief = heroIn(game.puzzle, game.session.state(), CharacterType::Thief).controller;
    game.run({ .right = { true, true } }, 0.002f);
    while (game.session.activeHeroController() != thief) game.session.cycleActiveHero();
    bool pressed = false;
    float last = 1.0f;
    int still = 0;
    for (int step = 0; step < 3000; ++step) {
        const float x = game.presentation.movables()[1].renderPosition.x;
        still = x > last + 0.0001f || x >= 6.99f ? 0 : still + 1;
        // Two frames at most, where a leg ends inside one.
        CHECK(still <= 2);
        last = x;
        GameplayLoop::InputFrame input;
        if (!pressed && game.presentation.movables()[0].renderPosition.x >= 2.5f) {
            input.down.pressed = input.down.down = pressed = true;
        }
        game.run(input, 0.002f);
        if (pressed && !game.session.moving()) break;
    }
    const auto& state = game.session.state();
    CHECK(state.movables[0].cell == cell(3, 1));
    CHECK(state.movables[1].cell == cell(7, 3));
    GameplaySession restored;
    CHECK(restored.restore(game.puzzle, game.session.snapshot()));
    game.run({ .undoPressed = true }, 0.6f);
    game.run({ .undoPressed = true }, 1.5f);
    CHECK(game.session.state() == rules::initialState(game.puzzle));
}

// Where in the list the thing of that type is.
std::size_t thing(const GameState& state, TileType type)
{
    return static_cast<std::size_t>(
        std::ranges::find(state.movables, type, &GameState::Movable::type) - state.movables.begin());
}

// A pond with a mirror and a crystal in it, both sunk, and the hero on the crystal.
struct Pond {
    Puzzle puzzle = boardOf(R"(hero paladin
key c  crystal
key m  magic mirror north-east
board
=======
=======
=======
=======
Ccmm...
)");
    GameState state = rules::initialState(puzzle);
    GameState::Movable& crystal = state.movables[thing(state, TileType::Crystal)];
    GameState::Movable& mirror = state.movables[thing(state, TileType::MagicMirrorNorthEast)];
    GameState::Movable& other = state.movables[thing(state, TileType::MagicMirrorNorthEast) + 1];

    Pond()
    {
        crystal.cell = cell(3, 1);
        mirror.cell = cell(3, 3);
        crystal.fallen = mirror.fallen = true;
    }
};

void testAMirrorWorksUnderWater()
{
    TEST("a mirror that has sunk moves a crystal that has sunk, and who stands on it falls in");
    Pond pond;
    pond.other.cell = cell(6, 4);
    pond.state.players[0].cell = cell(3, 1);
    const auto swapped = rules::activate(pond.puzzle, pond.state);
    CHECK(swapped.has_value());
    if (!swapped) return;
    const auto& crystal = swapped->movables[thing(*swapped, TileType::Crystal)];
    CHECK(crystal.cell == cell(5, 3) && crystal.fallen);
    const auto& hero = swapped->players[0];
    CHECK(hero.cell == cell(3, 1) && hero.drowned && hero.dead);

    // Each works only where it is: one in the water sees nobody above it, and one above
    // sees nothing in it.
    pond.crystal.cell = cell(0, 0);
    pond.state.players[0].cell = cell(3, 4);
    CHECK(!rules::activate(pond.puzzle, pond.state));
    Pond above;
    above.crystal.cell = cell(4, 3);
    above.mirror.fallen = false;
    above.mirror.cell = cell(4, 4);
    above.other.cell = cell(6, 4);
    CHECK(!rules::activate(above.puzzle, above.state));
}

void testTwoMirrorsMoveACrystalAndWhoStandsOnIt()
{
    TEST("a second mirror above the water takes along who stands on a crystal in it");
    Pond pond;
    pond.other.cell = cell(3, 3);
    pond.state.players[0].cell = cell(3, 1);
    const auto swapped = rules::activate(pond.puzzle, pond.state);
    CHECK(swapped.has_value());
    if (!swapped) return;
    const auto& crystal = swapped->movables[thing(*swapped, TileType::Crystal)];
    CHECK(crystal.cell == cell(5, 3) && crystal.fallen);
    CHECK(swapped->players[0].cell == cell(5, 3) && !swapped->players[0].dead);
}

void testWhatMagicDoesNotMoveStaysBehind()
{
    TEST("a mirror on a crystal that goes under water stays there, and sinks");
    Pond pond;
    pond.other.cell = cell(3, 1);
    const auto swapped = rules::activate(pond.puzzle, pond.state);
    CHECK(swapped.has_value());
    if (!swapped) return;
    const auto left = std::ranges::find(swapped->movables, pond.other.id, &GameState::Movable::id);
    CHECK(left->cell == cell(3, 1) && left->fallen && !left->dead);
    CHECK(swapped->movables[thing(*swapped, TileType::Crystal)].cell == cell(5, 3));
}

void testAMirrorSeesWhoStandsOnAPad()
{
    TEST("a mirror sees who stands on a lily pad, and puts it back onto the pad");
    std::vector<std::vector<std::string>> layers {
        { ".....", ".....", ".....", ".....", "..W.." },
        { "C    ", "     ", "  3  ", "     ", "  $  " },
        { "     ", "     ", "     ", "     ", "     " },
    };
    layers[2][4][2] = tileTypeToChar(TileType::Crystal);
    const Puzzle puzzle = Puzzle::loadFromLayers(layers, "mirror and pad");
    const auto before = rules::initialState(puzzle);
    const auto crystal = thing(before, TileType::Crystal);
    const auto pad = thing(before, TileType::LilyPad);
    CHECK(before.movables[crystal].cell == cell(2, 4) && before.movables[pad].cell == cell(2, 4));
    const auto swapped = rules::activate(puzzle, before);
    CHECK(swapped.has_value());
    if (!swapped) return;
    CHECK(swapped->movables[crystal].cell == cell(0, 2));
    CHECK(swapped->movables[pad] == before.movables[pad]);
    const auto back = rules::activate(puzzle, *swapped);
    CHECK(back.has_value());
    if (back) CHECK(back->movables[crystal].cell == cell(2, 4) && !back->movables[crystal].fallen);
}

void testASunkMirrorBreaksUnderWhatFallsOnIt()
{
    TEST("a sunk mirror breaks under a hero and under what is pushed onto it");
    Pond pond;
    pond.mirror.cell = cell(0, 3);
    pond.state.players[0].cell = cell(0, 4);
    const auto walked = rules::step(pond.puzzle, pond.state, Up);
    const auto broken = [](const GameState& state) {
        return state.movables[thing(state, TileType::MagicMirrorNorthEast)].dead;
    };
    CHECK(walked.players[0].cell == cell(0, 3) && walked.players[0].drowned && walked.players[0].dead);
    CHECK(broken(walked));

    // The key that walks there is not refused, and undo brings both back.
    GameplaySession session;
    session.resetToState(pond.state, pond.state.players[0].controller);
    session.queueMove(Up);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    (void)GameplayLoop::update(pond.puzzle, session, presentation, {}, 5.0f, true);
    CHECK(session.state().players[0].drowned && broken(session.state()));
    session.queueUndo();
    (void)GameplayLoop::update(pond.puzzle, session, presentation, {}, 5.0f, true);
    CHECK(session.state() == pond.state);

    // The same for a hero that another mirror puts there, and for an enemy.
    Pond thrown;
    thrown.crystal.cell = cell(0, 0);
    thrown.mirror.cell = cell(3, 1);
    thrown.other.cell = cell(3, 4);
    thrown.state.players[0].cell = cell(6, 4);
    const auto swapped = rules::activate(thrown.puzzle, thrown.state);
    CHECK(swapped && swapped->players[0].cell == cell(3, 1) && swapped->players[0].drowned && broken(*swapped));
    GameState hunted = pond.state;
    hunted.enemies.push_back({ .id = 77, .cell = cell(0, 3) });
    hunted.players[0].cell = cell(6, 4);
    hunted = rules::settled(pond.puzzle, hunted);
    CHECK(hunted.enemies[0].fallen && broken(hunted));

    // A vertical mirror there holds a hero and an enemy, and breaks under a thing.
    GameState upright = pond.state;
    upright.movables[thing(upright, TileType::MagicMirrorNorthEast)].type = TileType::MagicMirrorUpWest;
    const auto stands = rules::step(pond.puzzle, upright, Up);
    CHECK(stands.players[0].cell == cell(0, 3) && !stands.players[0].dead);
    CHECK(!stands.movables[thing(stands, TileType::MagicMirrorUpWest)].dead);
    upright.enemies.push_back({ .id = 77, .cell = cell(0, 3) });
    upright.players[0].cell = cell(6, 4);
    upright = rules::settled(pond.puzzle, upright);
    CHECK(!upright.enemies[0].fallen && !upright.movables[thing(upright, TileType::MagicMirrorUpWest)].dead);
    upright.enemies.clear();
    upright.movables[thing(upright, TileType::Crystal)].cell = cell(0, 3);
    upright.movables[thing(upright, TileType::Crystal)].fallen = false;
    upright = rules::settled(pond.puzzle, upright);
    CHECK(upright.movables[thing(upright, TileType::Crystal)].fallen);
    CHECK(upright.movables[thing(upright, TileType::MagicMirrorUpWest)].dead);

    Pond pushed;
    pushed.mirror.cell = cell(2, 3);
    pushed.crystal.cell = cell(1, 3);
    GameState state = pushed.state;
    auto& stone = state.movables[thing(state, TileType::MagicMirrorNorthEast) + 1];
    stone.cell = cell(1, 3);
    const EntityId pushedId = stone.id;
    state.players[0].cell = cell(0, 3);
    // The hero needs a floor of its own.
    auto floor = stone;
    floor.id = 99;
    floor.type = TileType::Crystal;
    floor.fallen = true;
    floor.cell = cell(0, 3);
    state.movables.push_back(floor);
    const auto after = rules::step(pushed.puzzle, state, Right);
    // The list may have moved since `stone` was taken.
    const auto now = std::ranges::find(after.movables, pushedId, &GameState::Movable::id);
    CHECK(now != after.movables.end());
    if (now == after.movables.end()) return;
    CHECK(after.players[0].cell == cell(1, 3));
    CHECK(now->cell == cell(2, 3) && now->fallen && !now->dead);
    CHECK(after.movables[thing(after, TileType::MagicMirrorNorthEast)].dead);
}

void testALevelMirrorOnLandBreaksUnderAHero()
{
    TEST("a level mirror breaks under a hero, who comes down in its place, and a vertical one holds");
    // Every level kind, walked onto from a ledge.
    for (const std::string_view kind : { "mirror north-east", "magic mirror north-east",
             "crystal magic mirror north-east", "magic mirror south-west" }) {
        const Puzzle high = boardOf("hero paladin\nkey m  " + std::string(kind) + R"(
board
%%m..
%%...
above
C....
.....
)");
        const GameState start = rules::initialState(high);
        const GameState walked = after(high, "RR");
        CHECK(walked.players[0].cell == cell(2, 0) && !walked.players[0].dead);
        CHECK(walked.movables[0].dead);
        // The hero goes on from there like from any floor.
        CHECK(after(high, "RRR").players[0].cell == cell(3, 0));

        // It breaks when the hero comes down, not when the step begins, and undo
        // brings it back.
        const GameState over = rules::step(high, after(high, "R"), Right);
        CHECK(over.movables[0].dead == (over.players[0].cell == cell(2, 0)));
        GameplaySession session;
        session.resetToState(start, start.players[0].controller);
        GameplayPresentation presentation;
        presentation.resetEntities(session.state());
        for (int step = 0; step < 2; ++step) {
            session.queueMove(Right);
            (void)GameplayLoop::update(high, session, presentation, {}, 5.0f, true);
        }
        CHECK(session.state().players[0].cell == cell(2, 0) && session.state().movables[0].dead);
        session.queueUndo();
        (void)GameplayLoop::update(high, session, presentation, {}, 5.0f, true);
        CHECK(!session.state().movables[0].dead && session.state().players[0].cell == cell(1, 0, 2));
    }

    // A vertical one is a step, also for a hero that it puts on top of itself.
    for (const std::string_view kind : { "mirror up west", "mirror down west", "magic mirror up west",
             "magic mirror down west" }) {
        const GameState stands = after(boardOf("hero paladin\nkey m  " + std::string(kind) +
            "\nboard\n%%m..\nabove\nC....\n"), "RR");
        CHECK(stands.players[0].cell == cell(2, 0, 2) && !stands.movables[0].dead);
    }
    const GameState thrown = after(boardOf("hero paladin\nkey m  magic mirror up west\nboard\n.....\n.C.m.\n.....\n"), "A");
    CHECK(thrown.players[0].cell == cell(3, 1, 2) && !thrown.movables[0].dead);

    // Bars over a level mirror hold the hero.
    const Puzzle barred = boardOf("hero paladin\nkey m  magic mirror north-east\nboard\n%%m..\nabove\n%%:..\nabove\nC....\n");
    const GameState held = after(barred, "RR");
    CHECK(held.players[0].cell == cell(2, 0, 3) && !held.movables[0].dead);

    // Pink light takes a hero from the floor under a level mirror, once that is broken. This light
    // goes on through the floor and out of the board.
    const Puzzle lit = loadWithBeamPower(boardSketch::parse(
        "hero paladin\nkey m  magic mirror north-east\nkey p  pink beam emitter west\nkey u  mirror down east\n"
        "board\n%m...%.\nabove\nC....%.\nabove\n.:...%.\nabove\n.u...p.\n"), "lit level mirror");
    const GameState broke = after(lit, "R");
    CHECK(std::ranges::any_of(rules::traceBeams(lit, rules::initialState(lit)).cells,
        [](const auto& at) { return at.cell == cell(1, 0, 2) && at.color == BeamColor::Pink; }));
    CHECK(broke.players[0].dead && broke.movables[0].dead);

    // Things and enemies stand on a mirror, and it goes with a hero that falls from higher up.
    const Puzzle flat = boardOf("hero paladin\nkey c  crystal\nkey m  magic mirror north-east\nboard\n....\nCcm.\nabove\n....\n....\nabove\n....\n....\n");
    GameState state = rules::initialState(flat);
    const std::size_t mirror = thing(state, TileType::MagicMirrorNorthEast);
    GameState loaded = state;
    loaded.movables[thing(state, TileType::Crystal)].cell = cell(2, 1, 2);
    loaded = rules::settled(flat, loaded);
    CHECK(loaded.movables[thing(state, TileType::Crystal)].cell == cell(2, 1, 2) && !loaded.movables[mirror].dead);
    GameState guarded = state;
    guarded.enemies.push_back({ .id = 77, .cell = cell(2, 1, 2) });
    guarded = rules::settled(flat, guarded);
    CHECK(guarded.enemies[0].cell == cell(2, 1, 2) && !guarded.movables[mirror].dead);
    GameState dropped = state;
    dropped.players[0].cell = cell(2, 1, 3);
    dropped = rules::settled(flat, dropped);
    CHECK(dropped.players[0].cell == cell(2, 1) && !dropped.players[0].dead && dropped.movables[mirror].dead);
    // Two of them, one on the other, break one after the other.
    GameState stacked = state;
    auto second = stacked.movables[mirror];
    second.id = 78;
    second.cell = cell(2, 1, 2);
    stacked.movables.push_back(second);
    stacked.players[0].cell = cell(2, 1, 3);
    stacked = rules::settled(flat, stacked);
    CHECK(stacked.players[0].cell == cell(2, 1) && stacked.movables[mirror].dead && stacked.movables.back().dead);
}

} // namespace

int main()
{
    testAMirrorWorksUnderWater();
    testTwoMirrorsMoveACrystalAndWhoStandsOnIt();
    testWhatMagicDoesNotMoveStaysBehind();
    testAMirrorSeesWhoStandsOnAPad();
    testASunkMirrorBreaksUnderWhatFallsOnIt();
    testALevelMirrorOnLandBreaksUnderAHero();
    testAFallTakesOneLayerAtATime();
    testUndoAndCheckpointsDuringAFall();
    testRunningAndTheSpeedOfTime();
    testHeroesMoveHeroes();
    testArrivalsOnAHeadDoNotGoAlong();
    testTheBardLetsGoOverAGapAndMovesARaft();
    testLinesBendAtMirrors();
    testATreeStandsWhereItWasMade();
    testGatesThatLiftAndGatesOverAGoal();
    testAGateLiftsIntoPinkLight();
    testTheDruidReachesAlongPinkLight();
    testTheDruidDoesNotReachUp();
    testAPressedKeyActsDuringAFall();
    testAKeyWaitsForWhatIsFallingPast();
    testTheFirstLayerDoesNotWaitForAKey();
    testNobodyCarriesOnOverAGap();
    testAnEnemyStrikesWhoStandsOnIt();
    testUnitsStandUnderAGrate();
    testNothingRisesThroughAGrate();
    testPinkLightTakesWhatAMirrorPutsDown();
    testASwapIntoPinkLightTakesTwoSteps();
    testTheImageOfAMirrorIsWhereItComesOut();
    testAReflectionIsTurnedAsInTheMirror();
    testAHeroGetsUpAfterAVerticalMirror();
    testAHeroThatAMirrorMakesLiesToo();
    testRootsEncloseWhatIsUnderATree();
    testATurretTurnsWithTheBard();
    testWhatFallsTogetherStaysLevelInASwap();
    testAnEnemyGateCanCountOnePartOfTheBoard();
    testAPlateUnderWaterIsPressedByWhatSinks();
    testALampThatShinesUp();
    testALampThatShinesDown();
    testACrystalMagicMirrorIsReflectedAndLit();
    testThePrismPaintsTheLampAhead();
    testACrystalLampIsACrystalThatShines();
    testActivateBringsSomeoneIntoTheLineOfATurret();
    testAnEnemyInTheAirDoesNotStrike();
    testWhoStartsUnderFireStartsDead();
    testASwapGoesTheWayTheWitchLooks();
    testHeroesThatMoveAsOne();
    testAPushFailsWhenAHeroStepsOffInTheSameMoment();
    testAThiefCatchesWhatSlidesPast();
    testWhatIsLeftOfACaughtSlideGoesOn();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "sinking star rules: " << checks << " checks passed\n";
    return 0;
}
