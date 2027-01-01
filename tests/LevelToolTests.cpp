// Drawings of boards, lists of moves, what can be seen of a board, and the
// commands of the level tool that put them together.

#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/BoardSketch.hpp"
#include "engine/DemoList.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/LevelTool.hpp"
#include "engine/Lookup.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/MoveScript.hpp"
#include "engine/PieceVisibility.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/SolutionRoute.hpp"
#include "engine/SolutionStore.hpp"
#include "engine/WallDecorations.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef SOKOBAN_TEST_SOURCE_DIR
#error "SOKOBAN_TEST_SOURCE_DIR must name the repository root"
#endif

namespace {

using namespace sokoban;

std::string readText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

void writeText(const std::filesystem::path& path, std::string_view text)
{
    std::ofstream(path, std::ios::binary) << text;
}

TileType tileAt(const Puzzle::Definition& board, GridPosition3 cell)
{
    const auto& rows = board.layers.at(static_cast<std::size_t>(cell.z));
    return charToTileType(rows.at(static_cast<std::size_t>(cell.y)).at(static_cast<std::size_t>(cell.x)))
        .value_or(TileType::Air);
}

void testDrawingBecomesABoard()
{
    TEST("a drawing becomes a wired board");
    const auto board = boardSketch::parse(R"(// Two circuits.
hero cleric
key p  plate cyan
key D  gate cyan open
key c  crystal on plate cyan
key b  rock on water
fence 1,2 east

board
#######
#C.c.D#
#PRp.G#
#=b~_E#
)");
    CHECK(Puzzle::loadFromDefinition(board, "drawing").playerStarts().at(0).character == CharacterType::Cleric);
    CHECK(tileTypeIsWall(tileAt(board, { 0, 0, 1 })) && tileTypeIsGround(tileAt(board, { 0, 0, 0 })));
    CHECK(tileTypeIsPlayerStart(tileAt(board, { 1, 1, 1 })));
    CHECK(tileAt(board, { 3, 1, 1 }) == TileType::Crystal);
    CHECK(board.plates.size() == 1 && board.plates[0].cell == GridPosition3({ 3, 1, 1 }) &&
        board.plates[0].tile == TileType::PressurePlate);
    CHECK(board.gates.size() == 2);
    const auto* cyan = findIn(board.gates, GridPosition3 { 5, 1, 1 }, &Puzzle::Gate::cell);
    const auto* yellow = findIn(board.gates, GridPosition3 { 5, 2, 1 }, &Puzzle::Gate::cell);
    CHECK(cyan && cyan->startOpen &&
        cyan->pressurePlates == std::vector<GridPosition3>({ { 3, 1, 1 }, { 3, 2, 1 } }));
    CHECK(yellow && !yellow->startOpen && yellow->pressurePlates == std::vector<GridPosition3>({ { 1, 2, 1 } }));
    CHECK(board.fences == std::vector<Puzzle::Fence>({ { { 1, 2, 1 }, TileType::FenceEast } }));
    // Water beside open air is only where it is drawn.
    CHECK(!board.waterLayer && tileAt(board, { 1, 3, 0 }) == TileType::Water &&
        tileAt(board, { 2, 3, 0 }) == TileType::Water && tileAt(board, { 2, 3, 1 }) == TileType::Rock);
    CHECK(tileAt(board, { 3, 3, 0 }) == TileType::CrumblingFloor && tileAt(board, { 4, 3, 0 }) == TileType::Air);

    const auto lake = boardSketch::parse("board\n.C=E\n");
    CHECK(lake.waterLayer == 0U && tileAt(lake, { 2, 0, 0 }) == TileType::Air);
    // The Maker's first board has a hero in the corner, which is not drawn.
    CHECK(tileAt(lake, { 0, 0, 1 }) == TileType::Air);
}

void testDrawingWithLayersAndRecords()
{
    TEST("layers, settings and records of a drawing");
    const auto board = boardSketch::parse(R"(key e  elevator 1 3
key L  lock plate enabled
key V  minecart west on rail stop east-west
@camera {"pitch":40.0,"yaw":10.0}
board
C.e%L
above
...%.
above
...E.
)");
    CHECK(board.layers.size() >= 4);
    CHECK(board.elevators.size() == 1 && board.elevators[0].levels == std::vector<int>({ 1, 3 }));
    CHECK(board.lockPlates.size() == 1 && board.lockPlates[0].startEnabled);
    CHECK(tileTypeIsGround(tileAt(board, { 3, 0, 2 })) && tileAt(board, { 3, 0, 3 }) == TileType::End);
    CHECK(board.cameraAngles.has_value());

    const auto sunken = boardSketch::parse("water 1\nfloor\n%%%%\nboard\n==C=\nabove\n...E\n");
    CHECK(sunken.waterLayer == 1U && tileTypeIsGround(tileAt(sunken, { 0, 0, 0 })));

    const auto doors = boardSketch::parse(
        "key a  wardrobe thief\nkey b  wardrobe bard horizontal\nkey c  wardrobe witch vertical\nboard\nCabcE\n");
    CHECK(tileAt(doors, { 3, 0, 1 }) == TileType::WardrobeWitch);
    CHECK(doors.tileRotations == std::vector<Puzzle::TileRotation>({ { { 3, 0, 1 }, 1 } }));
    const std::string redrawn = boardSketch::write(doors);
    CHECK_MESSAGE(redrawn.find("wardrobe witch vertical\n") != std::string::npos, redrawn.c_str());
    CHECK(boardSketch::parse(redrawn).tileRotations == doors.tileRotations);

    // Heroes of one color move as one.
    const auto together = boardSketch::parse("key a  paladin blue\nboard\na.a.C\n");
    CHECK(together.objectLinks.size() == 2);
    const std::string pair = boardSketch::write(together);
    CHECK_MESSAGE(pair.find("paladin blue\n") != std::string::npos, pair.c_str());
    CHECK(boardSketch::parse(pair).objectLinks == together.objectLinks);
}

void testThingsUnderAGrate()
{
    TEST("a drawing says what is under a grate in its own cell");
    const auto board = boardSketch::parse(
        "hero knight\nkey a  rock on plate under grate\nkey b  enemy under grate\nboard\nCa:E\nabove\n.b..\n");
    CHECK(board.fences == std::vector<Puzzle::Fence>({ { { 1, 0, 1 }, TileType::GrateFloor },
        { { 1, 0, 2 }, TileType::GrateFloor } }));
    CHECK(tileAt(board, { 1, 0, 1 }) == TileType::Rock && board.plates.size() == 1);
    const auto drawing = boardSketch::write(board);
    CHECK(drawing.find("rock on plate under grate") != std::string::npos);
    CHECK(drawing.find("enemy under grate") != std::string::npos);
    CHECK(boardSketch::parse(drawing).fences == board.fences);
}

void testGroundOfADrawing()
{
    const auto plain = boardSketch::parse("board\nCE\n").groundSplats;
    CHECK(plain.size() == 1 && plain[0].base == "GroundGrass" && plain[0].detail == plain[0].base &&
        plain[0].texture2 == plain[0].base && plain[0].texture3 == plain[0].base);
    const auto chosen = boardSketch::parse(
        "@groundsplat {\"base\":\"GroundRock\",\"color\":[1,1,1],\"detail\":\"GroundGrass\","
        "\"mask\":\"GroundSplatMap\",\"name\":\"Mine\"}\nboard\nCE\n").groundSplats;
    CHECK(chosen.size() == 1 && chosen[0].name == "Mine" && chosen[0].base == "GroundRock");
}

void testMistakesInDrawings()
{
    TEST("mistakes in drawings name their line");
    const auto complaint = [](std::string_view text) -> std::string {
        try {
            (void)boardSketch::parse(text);
        } catch (const std::exception& error) {
            return error.what();
        }
        return "none";
    };
    const auto says = [&](std::string_view text, std::string_view expected) {
        const std::string actual = complaint(text);
        CHECK_MESSAGE(actual.find(expected) != std::string::npos, actual.c_str());
    };
    says("board\nC.q.E\n", "line 2: 'q' has no meaning yet");
    says("hero nobody\nboard\nCE\n", "line 1: there is no hero called 'nobody'");
    says("\nkey q  granite\nboard\nCE\n", "line 2: there is no tile called 'granite'");
    says("key q  rock heavy\nboard\nCE\n", "'heavy' says nothing about a rock");
    says("key q  wall cyan\nboard\nCE\n", "a wall has no color");
    says("key q  rock vertical\nboard\nCE\n", "'vertical' says nothing about a rock");
    says("key q  rock on rock\nboard\nCqE\n", "a rock cannot stand on a rock");
    says("key .  rock\nboard\nCE\n", "'.' is always an empty cell");
    says("fence 1 east\nboard\nCE\n", "a fence is written as in");
    says("above\nCE\n", "the order is");
    says("hero cleric\n", "a drawing needs rows");
}

// By way of a drawing, a board loses its looks and nothing that it is played
// with. The recordings know: they compare the state after every timed input.
void testCampaignSurvivesBeingDrawn()
{
    TEST("the campaign's recorded solutions solve its redrawn boards");
    const std::filesystem::path root(SOKOBAN_TEST_SOURCE_DIR);
    std::size_t replayed = 0;
    const auto catalog = loadPuzzleCatalog(root / "campaign");
    for (const auto& entry : catalog.puzzles) {
        try {
            const auto original = Puzzle::loadDefinitionFromFile(entry.path);
            const std::string drawing = boardSketch::write(original);
            const auto redrawn = boardSketch::parse(drawing);
            CHECK_MESSAGE(boardSketch::write(redrawn) == drawing, entry.name.c_str());
            const auto recording = root / "solutions" / solution::fileNameFor(entry.id);
            if (!std::filesystem::exists(recording)) continue;
            const auto known = solution::parse(readText(recording));
            const auto report = solution::replay(Puzzle::loadFromDefinition(original, entry.name), known);
            if (!report.passed) continue; // solution_replay is about those.
            const auto again = solution::replay(Puzzle::loadFromDefinition(redrawn, entry.name), known);
            CHECK_MESSAGE(again.passed, (entry.name + ": " + again.message).c_str());
            ++replayed;
        } catch (const std::exception& error) {
            CHECK_MESSAGE(false, (entry.name + ": " + error.what()).c_str());
        }
    }
    CHECK(!catalog.puzzles.empty() && replayed * 2 > catalog.puzzles.size());
}

struct Played {
    GameState state;
    std::size_t keys = 0;
    int pictures = 0;
    bool gaveUp = false;
};

Played play(const Puzzle& puzzle, std::string_view moves)
{
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    MoveScript script(MoveScript::parse(moves).value());
    Played played;
    for (;;) {
        GameplayLoop::InputFrame input;
        const auto step = script.advance(session, input);
        if (step == MoveScript::Step::Done) break;
        if (step == MoveScript::Step::Picture) {
            CHECK(!session.moving());
            ++played.pictures;
        }
        (void)GameplayLoop::update(puzzle, session, presentation, input, 1.0f / 60.0f, true);
    }
    played.state = session.state();
    played.keys = script.pressed();
    played.gaveUp = script.gaveUpWaiting();
    return played;
}

void testMoveScripts()
{
    TEST("each key of a list of moves waits for the one before");
    CHECK(MoveScript::parse(" r r\nL* ") == "RRL*");
    CHECK(!MoveScript::parse("RRX"));
    CHECK(MoveScript::parse("r!r") == "R!R");

    const auto board = boardSketch::parse("board\nC.I....\n......E\n");
    const Puzzle puzzle = Puzzle::loadFromDefinition(board, "script");
    const auto pushed = play(puzzle, "*RR* D");
    CHECK(pushed.keys == 3 && pushed.pictures == 2 && !pushed.gaveUp);
    CHECK(pushed.state.players[0].cell == GridPosition3({ 2, 1, 1 }));
    // A film goes on over the keys and changes nothing about them.
    CHECK(play(puzzle, "!RR!D").state == pushed.state);
    // The ice slid all the way, and off the board, before the next key.
    CHECK(pushed.state.movables[0].dead || pushed.state.movables[0].cell.x > 3);
    CHECK(play(puzzle, "RRZZ").state == play(puzzle, "").state);
    CHECK(play(puzzle, "RRS").state.players[0].cell == GridPosition3({ 0, 0, 1 }));
}

void testStateDrawing()
{
    TEST("a board in play is drawn with what has changed");
    const auto board = boardSketch::parse("key p  plate cyan\nkey D  gate cyan\nboard\nCRp.D.E\n");
    const Puzzle puzzle = Puzzle::loadFromDefinition(board, "state");
    BoardStateDrawing drawing(puzzle, board);
    CHECK(drawing.draw(play(puzzle, "").state) == "layer 1\nCRp.g.E\n");
    CHECK(drawing.draw(play(puzzle, "R").state) == "layer 1\n.CR.'.E\n");
    CHECK(drawing.key() == "  g  gate cyan\n  p  plate cyan\n");

    // A rock that comes down onto one that sank is drawn over it.
    const auto shore = boardSketch::parse("board\n.CR=.E\nabove\n..R...\n");
    const Puzzle water = Puzzle::loadFromDefinition(shore, "water");
    BoardStateDrawing filling(water, shore);
    CHECK(filling.draw(play(water, "R").state) == "layer 1\n..CR.E\n");
    CHECK(filling.draw(play(water, "RR").state) == "layer 1\n...CRE\n");
}

const PieceView* viewOf(const std::vector<PieceView>& views, GridPosition3 cell)
{
    return findIn(views, cell, &PieceView::cell);
}

void testHiddenPieces()
{
    TEST("what stands in front of a piece hides it");
    const auto views = pieceViews(boardSketch::parse(
        "key s  portal south\nkey n  portal north\n"
        "board\n.P.P.P.PE\n.#.R.G.n.\nC......s.\nabove\n.........\n.#.R.....\n"));
    const auto* behindWall = viewOf(views, { 1, 0, 1 });
    const auto* behindRock = viewOf(views, { 3, 0, 1 });
    const auto* behindGate = viewOf(views, { 5, 0, 1 });
    const auto* behindPortal = viewOf(views, { 7, 0, 1 });
    const auto* open = viewOf(views, { 8, 0, 1 });
    CHECK(behindWall && behindWall->hidden() && behindWall->visiblePastUnits < PieceView::hardToSee);
    CHECK(behindRock && behindRock->hidden() && behindRock->visiblePastUnits > 0.9f);
    // A gate can be seen through, and so can a portal, but only from behind.
    CHECK(behindGate && behindGate->visible > 0.9f);
    CHECK(behindPortal && behindPortal->hidden());
    CHECK(open && open->visible > 0.9f);
    const auto fromBehind = pieceViews(boardSketch::parse(
        "key s  portal south\nkey n  portal north\nboard\nP.E\ns.n\nC..\n"));
    const auto* pastHoop = viewOf(fromBehind, { 0, 0, 1 });
    CHECK(pastHoop && pastHoop->visible > 0.9f);
    CHECK(pieceViews({}).empty());

    const auto problems = MakerSession::problemsOf(boardSketch::parse("board\nC.P.E\n..#..\n..G..\nabove\n.....\n..#..\n"));
    CHECK(problems.size() == 1 && problems[0].kind == MakerSession::ProblemKind::HiddenPiece &&
        problems[0].cell == GridPosition3({ 2, 0, 1 }));
    CHECK(MakerSession::problemsOf(boardSketch::parse("board\nC.P.E\n..G..\n")).empty());
    const auto attacked = MakerSession::problemsOf(
        boardSketch::parse("hero bard\nkey t  turret east\nboard\nt..C.E\n"));
    CHECK(attacked.size() == 1 && attacked[0].kind == MakerSession::ProblemKind::StartsDead &&
        attacked[0].cell == (GridPosition3 { 3, 0, 1 }));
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

void testLooseWalls()
{
    TEST("a decoration that looks like a wall stands beside a block or at an edge");
    auto board = boardSketch::parse("board\nC...E\n..#..\n.....\n");
    const auto loose = [&](std::string_view model, Vec3 position, float turn) {
        board.decorations = { { .model = std::string(model), .position = position, .rotationDegrees = { 0.0f, 0.0f, turn } } };
        return looseWallDecorations(board);
    };
    const auto between = [](GridPosition3 cell, GridPosition3 beyond) {
        return std::vector<LooseWallDecoration> { { .cell = cell, .beyond = beyond } };
    };
    constexpr std::string_view stones = "TileDecorationDryStoneEdge01";
    // North, east, south and west of the cell left of the wall.
    CHECK(loose(stones, { 1.5f, 1.5f, 1.0f }, 0.0f) == between({ 1, 1, 1 }, { 1, 0, 1 }));
    CHECK(loose(stones, { 1.5f, 1.5f, 1.0f }, 90.0f).empty());
    CHECK(loose(stones, { 1.5f, 1.5f, 1.0f }, 180.0f) == between({ 1, 1, 1 }, { 1, 2, 1 }));
    CHECK(loose(stones, { 1.5f, 1.5f, 1.0f }, -90.0f) == between({ 1, 1, 1 }, { 0, 1, 1 }));
    // The edges of the board, and all sides of a piece that has several.
    CHECK(loose(stones, { 1.5f, 0.5f, 1.0f }, 0.0f).empty() && loose(stones, { 4.5f, 1.5f, 1.0f }, 90.0f).empty());
    CHECK(loose("TileDecorationScreeCorner02", { 4.5f, 0.5f, 1.0f }, 0.0f).empty());
    CHECK(loose("TileDecorationScreeCorner02", { 4.5f, 1.5f, 1.0f }, 0.0f).size() == 1);
    // Fences stand on the line between two cells.
    CHECK(loose("TileDecorationWattleSection01", { 2.5f, 2.91f, 1.0f }, 180.0f).empty());
    CHECK(loose("TileDecorationWattleSection01", { 2.91f, 2.5f, 1.0f }, 90.0f).size() == 1);
    // A ledge over floor can be walked off, from any height, and so past what is at its foot.
    board = boardSketch::parse("board\n%%..E\n%%.=_\nabove\nC....\n%....\nabove\n.....\n.....\n");
    CHECK(loose(stones, { 1.5f, 0.5f, 2.0f }, 90.0f) == between({ 1, 0, 2 }, { 2, 0, 2 }));
    CHECK(loose(stones, { 0.5f, 1.5f, 3.0f }, 0.0f) == between({ 0, 1, 3 }, { 0, 0, 3 }));
    CHECK(loose(stones, { 2.5f, 0.5f, 1.0f }, -90.0f) == between({ 2, 0, 1 }, { 1, 0, 1 }));
    CHECK(loose("TileDecorationRopeSection01", { 1.91f, 0.5f, 2.0f }, 90.0f).size() == 1);
    // Nobody gets over water, over nothing or through a real fence.
    CHECK(loose(stones, { 2.5f, 1.5f, 1.0f }, 90.0f).empty() && loose(stones, { 4.5f, 0.5f, 1.0f }, 180.0f).empty());
    board.fences = { { .cell = { 2, 0, 2 }, .tile = TileType::FenceWest } };
    CHECK(loose(stones, { 1.5f, 0.5f, 2.0f }, 90.0f).empty());
    // A river that fills its layer has a bed, and nobody walks down to it.
    board = boardSketch::parse("water 1\nfloor\n%%%%\nboard\n%%..\nabove\nC.E.\n");
    CHECK(loose(stones, { 1.5f, 0.5f, 2.0f }, 90.0f).empty());
    // With more of the level across the water it is a channel, which can be bridged.
    board = boardSketch::parse("water 1\nfloor\n%%%%%%\nboard\n%%..%.\n%%...#\nabove\nC.E...\n.....#\n");
    CHECK(loose(stones, { 1.5f, 0.5f, 2.0f }, 90.0f) == between({ 1, 0, 2 }, { 2, 0, 2 }));
    CHECK(loose(stones, { 4.5f, 0.5f, 2.0f }, -90.0f).size() == 1 && loose(stones, { 4.5f, 0.5f, 2.0f }, 90.0f).empty());
    CHECK(loose(stones, { 1.5f, 1.5f, 2.0f }, 90.0f).size() == 1);
    // Plants may grow anywhere.
    CHECK(loose("TileDecorationGrassEdge01", { 1.5f, 1.5f, 1.0f }, 0.0f).empty());

    const std::filesystem::path campaign = std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) / "campaign";
    for (const auto& entry : loadPuzzleCatalog(campaign).puzzles)
        CHECK(looseWallDecorations(Puzzle::loadDefinitionFromFile(entry.path)).empty());
}

void testCommands()
{
    TEST("the level tool's commands");
    const ScopedTestDirectory temp("level_tool");
    const auto file = [&](const char* name) { return (temp.path() / name).string(); };
    writeText(file("one.txt"), "board\n###\nC.E\n");
    writeText(file("two.txt"), "board\nC..E\n");
    writeText(file("bad.txt"), "board\nC.q\n");
    writeText(file("behind.txt"), "board\nC.E\n..#\nabove\n...\n..#\n");

    CHECK(run({}).code == 2 && run({ "dance" }).code == 2 && run({ "show" }).code == 2);
    CHECK(run({ "show", file("missing.scr") }).code == 1);
    const auto bad = run({ "make", file("bad.txt"), file("bad.scr") });
    CHECK(bad.code == 1 && bad.has("bad.txt, line 2") && !std::filesystem::exists(file("bad.scr")));

    CHECK(run({ "make", file("one.txt"), file("one.scr") }).code == 0);
    CHECK(run({ "make", file("two.txt"), file("two.scr") }).code == 0);
    CHECK(run({ "show", file("one.scr") }).text == "hero paladin\nboard\n###\nC.E\n");
    CHECK(run({ "check", file("one.scr"), file("two.txt") }).code == 0);
    const auto behind = run({ "check", file("behind.txt") });
    CHECK(behind.code == 1 && behind.has("2,0: only 0% of the goal can be seen"));

    writeText(file("loose.txt"), "@decoration {\"model\":\"TileDecorationHedgeEdge01\",\"position\":[1.5,0.5,1],"
        "\"rotation\":[0,0,0],\"scale\":[1,1,1]}\n"
        "board\nC.E\n...\n");
    CHECK(run({ "check", file("loose.txt") }).code == 0);
    writeText(file("loose.txt"), "@decoration {\"model\":\"TileDecorationHedgeEdge01\",\"position\":[1.5,1.5,1],"
        "\"rotation\":[0,0,0],\"scale\":[1,1,1]}\n"
        "board\nC.E\n...\n");
    const auto looseWall = run({ "check", file("loose.txt") });
    CHECK(looseWall.code == 1 && looseWall.has("1,1: TileDecorationHedgeEdge01 looks like a wall"));

    const std::string campaign = (std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) / "campaign").string();
    CHECK(run({ "islands", file("one.txt"), "--campaign", campaign }).code == 2);
    CHECK(run({ "islands", file("two.scr"), "--campaign", campaign }).code == 0 &&
        readText(file("two.scr")).find("@islands") != std::string::npos);

    writeText(file("endless.txt"), "board\nC..\n");
    const auto endless = run({ "check", file("endless.txt") });
    CHECK(endless.code == 1 && endless.has("there is no goal"));

    const auto solved = run({ "play", file("one.scr"), "URR" });
    CHECK(solved.code == 0 && solved.has("1 U  (nothing changed)") && solved.has("Solved with 3 keys."));
    CHECK(run({ "play", file("one.scr"), "R" }).has("Not solved after 1 keys."));
    CHECK(!run({ "play", file("one.scr"), "RL", "--last" }).has("1 R"));
    CHECK(run({ "play", file("one.scr"), "L" }).has("1 L  (nothing changed)"));
    CHECK(run({ "play", file("one.scr"), "Q" }).code == 2);

    const std::string drafts = file("maker-drafts");
    const auto save = [&](std::vector<std::string> words) {
        words.insert(words.begin(), "save");
        words.insert(words.end(), { "--drafts", drafts });
        return run(words);
    };
    // Not even an empty library is made up.
    CHECK(save({ "Level", file("one.scr") }).code == 1);
    std::filesystem::create_directory(drafts);
    CHECK(save({ "Level", file("two.scr"), "--replaces", file("one.scr") }).code == 1);
    CHECK(save({ "Level", file("one.scr") }).code == 0);
    const MakerDraftStore store(drafts);
    const auto one = Puzzle::loadDefinitionFromFile(file("one.scr"));
    const auto two = Puzzle::loadDefinitionFromFile(file("two.scr"));
    CHECK(store.load("Level") == one);
    CHECK(run({ "list", "--drafts", drafts }).text == "Level\n");
    // A level that is there stays as it is, unless nobody touched it.
    CHECK(save({ "Level", file("two.scr") }).code == 1 && store.load("Level") == one);
    CHECK(save({ "Level", file("one.scr"), "--replaces", file("two.scr") }).code == 1 && store.load("Level") == one);
    CHECK(save({ "Level", file("two.scr"), "--replaces", file("one.scr") }).code == 0 && store.load("Level") == two);
    CHECK(run({ "export", "Level", file("copy.txt"), "--drafts", drafts }).code == 0);
    CHECK(readText(file("copy.txt")) == "hero paladin\nboard\nC..E\n");

    const auto record = [&](const char* moves) {
        return run({ "record", "Level", moves, "--drafts", drafts, "--solutions", file("solutions"),
            "--campaign", file("no-campaign") });
    };
    CHECK(record("RR").code == 1 && record("X").code == 2);
    CHECK(!std::filesystem::exists(file("solutions")));
    CHECK(record("RRR").has("Recorded a solution of 'Level' with 3 keys."));
    CHECK(record("RLRRR").has("'Level' already has a solution with 3 keys."));
    const auto recordings = solution::findRecordings(file("solutions"), two, "Level");
    CHECK(recordings.size() == 1 && recordings.front().run.inputCount == 3);

    // The recording can be played, also on a board that it was not made for.
    std::string recording;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(file("solutions"))) {
        if (entry.path().extension() == ".solution") recording = entry.path().string();
    }
    CHECK(run({ "play", file("two.scr"), recording, "--last" }).has("Solved with 3 keys."));
    CHECK(run({ "play", file("two.scr"), recording, "--crossings" }).text ==
        "0,0,1 1,0,1\n1,0,1 2,0,1\n2,0,1 3,0,1\nSolved with 3 keys.\n");
    writeText(file("wider.txt"), "board\nC..E\n....\n");
    CHECK(run({ "play", file("wider.txt"), recording, "--last" }).has("Solved with 3 keys."));
    writeText(file("blocked.txt"), "board\nC.#E\n....\n");
    CHECK(run({ "play", file("blocked.txt"), recording }).code == 1);
}

void testTileUsage()
{
    TEST("tiles that no level has together");
    const ScopedTestDirectory temp("level_tool_usage");
    const auto campaign = temp.path() / "campaign";
    const auto drafts = temp.path() / "maker-drafts";
    std::filesystem::create_directories(campaign / "puzzles");
    std::filesystem::create_directories(drafts);
    MakerDraftStore store(drafts);
    (void)store.save("Ice", boardSketch::parse("board\nCIE\n"));
    (void)store.save("Rock", boardSketch::parse("board\nCRE\n"));
    const std::vector<std::string> places { "--campaign", campaign.string(), "--drafts", drafts.string() };
    const auto usage = [&](std::vector<std::string> words) {
        words.insert(words.begin(), "usage");
        words.insert(words.end(), places.begin(), places.end());
        return run(words);
    };
    const auto ice = usage({ "ice" });
    CHECK_MESSAGE(ice.code == 0 && ice.has("ice: 1 level\n") && ice.has("never with rock\n"), ice.text.c_str());
    CHECK(!ice.has("rock: "));
    CHECK(usage({}).has("lily pad: 0 levels\n"));
    CHECK(usage({ "granite" }).code == 2);
}

void testDemo()
{
    TEST("the campaign of a demo from its list");
    const ScopedTestDirectory temp("level_tool_demo");
    const auto drafts = temp.path() / "maker-drafts";
    std::filesystem::create_directories(drafts);
    const auto saved = MakerDraftStore(drafts).save("Ice", boardSketch::parse("board\nCIE\n"));
    DemoList list;
    list.groups = { { .name = "Cold", .levels = {} } };
    list.add(0, saved.id, saved.name);
    const auto file = temp.path() / "demo.json";
    saveDemoList(file, list);
    const auto out = temp.path() / "campaign";
    const auto made = run({ "demo", file.string(), out.string(), "--drafts", drafts.string(), "--build", "now" });
    CHECK_MESSAGE(made.code == 0 && made.has("Wrote 1 level in 1 group"), made.text.c_str());
    CHECK(loadDemoList(demoListPath(out), true).build == "now");
    CHECK(loadPuzzleCatalog(out).puzzles.size() == 1);

    // The game checks a demo with the solutions of the Maker's levels.
    const auto solutions = temp.path() / "solutions";
    const auto folder = temp.path() / "route";
    const auto route = [&] {
        return run({ "route", out.string(), folder.string(), "--solutions", solutions.string(),
            "--campaign", (temp.path() / "none" / "campaign").string() });
    };
    CHECK(route().code == 1 && !std::filesystem::exists(folder / "route.json"));
    CHECK(run({ "record", "Ice", "RR", "--drafts", drafts.string(), "--solutions", solutions.string(),
        "--campaign", (temp.path() / "none" / "campaign").string() }).code == 0);
    const auto written = route();
    CHECK_MESSAGE(written.code == 0 && written.has("1 of 1 level can be checked"), written.text.c_str());
    CHECK(compileSolutionRoute(loadSolutionRoute(folder / "route.json"), out, folder).segments.size() == 1);
    list.groups[0].levels[0].puzzle = "nothing";
    saveDemoList(file, list);
    CHECK(run({ "demo", file.string(), out.string(), "--drafts", drafts.string() }).code == 1);
}

} // namespace

int main()
{
    testDrawingBecomesABoard();
    testDrawingWithLayersAndRecords();
    testGroundOfADrawing();
    testThingsUnderAGrate();
    testMistakesInDrawings();
    testCampaignSurvivesBeingDrawn();
    testMoveScripts();
    testStateDrawing();
    testHiddenPieces();
    testLooseWalls();
    testCommands();
    testTileUsage();
    testDemo();
    std::cout << (checks - failures) << '/' << checks << " level tool checks passed\n";
    return failures == 0 ? 0 : 1;
}
