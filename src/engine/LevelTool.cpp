#include "engine/LevelTool.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/BoardSolver.hpp"
#include "engine/DemoCampaign.hpp"
#include "engine/DemoList.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Lookup.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/MakerTileGraph.hpp"
#include "engine/MoveScript.hpp"
#include "engine/PieceVisibility.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/SaveStore.hpp"
#include "engine/SolutionPlayback.hpp"
#include "engine/SolutionRoute.hpp"
#include "engine/SolutionStore.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/WallDecorations.hpp"
#include "engine/render/BackgroundIslandBake.hpp"

#include <format>
#include <chrono>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <map>
#include <numeric>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

constexpr std::string_view help = R"(A board is a .scr file of the game, or a drawing in any other file.

  make DRAWING BOARD.scr     turn a drawing into a board the game can open
  show BOARD                 print a board as a drawing
  check BOARD...             what the Maker would warn about, what is hard to
                             see from the game's camera, and decorations that
                             look like a wall where a hero can walk.
                             --all lists how much shows of every piece
  islands BOARD...           arrange the islands in the sky under a board, as
                             the Maker does when it saves one
  play BOARD MOVES           play moves with the game's rules and print the
                             board after each. U D L R walk, A activate,
                             G gem, C next hero, Z undo, S start over,
                             . wait. A .solution file does as well.
                             --last prints only the end, and --crossings only
                             the lines between cells that something crosses
  solve BOARD                the shortest solution step by step, and how hard
                             the board is
  rate BOARD...              the same numbers for many boards, a line for each
  rank [NAME...]             the levels in the Maker, or some of them, by how
                             hard they are for a person
  needs BOARD                what becomes of it without each piece, wall and
                             mechanic, which shows what it could do without
  list                       the levels in the Maker
  export NAME FILE           copy a level out of the Maker
  save NAME BOARD            add a new level to the Maker. A name that is
                             taken is refused, unless --replaces OLD names a
                             board and the level still is exactly that
  record NAME MOVES          keep moves that solve a level in the Maker, for
                             its Play Solution button
  demo LIST FOLDER           write the campaign that a demo is packaged from:
                             the levels of a list such as demo/demo.json, as
                             they are saved in the Maker now
  route CAMPAIGN FOLDER      collect the recorded solutions of a campaign's
                             levels, such as a demo's, and a route.json with
                             which the game checks them all in one go
  usage [TILE...]            how many levels use each tile, and which tiles
                             were never used together

  --drafts DIR     the Maker's levels, if not those of this computer's player
  --campaign DIR   the shipped levels, if not ./campaign
  --solutions DIR  the recorded solutions, if not ./solutions
  --build TEXT     what a demo says about when it was made, today if not given
  --limit COUNT    how many positions solve, rate, rank and needs look at before
                   they give up on a board
)";

// Thrown for a command line that says nothing sensible.
struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Options {
    std::vector<std::string> arguments;
    std::filesystem::path drafts;
    std::filesystem::path campaign = "campaign";
    std::filesystem::path solutions = "solutions";
    std::string replaces;
    std::string build;
    bool lastOnly = false;
    bool crossings = false;
    bool allPieces = false;
    std::optional<std::size_t> positionLimit;
};

Options parseOptions(std::span<const std::string> words)
{
    Options options;
    for (std::size_t index = 0; index < words.size(); ++index) {
        const std::string& word = words[index];
        const auto value = [&] {
            if (++index >= words.size()) throw UsageError("missing value after " + word);
            return words[index];
        };
        if (word == "--drafts") options.drafts = value();
        else if (word == "--campaign") options.campaign = value();
        else if (word == "--solutions") options.solutions = value();
        else if (word == "--replaces") options.replaces = value();
        else if (word == "--build") options.build = value();
        else if (word == "--limit") {
            const std::string number = value();
            if (number.empty() || number.size() > 9 || number.find_first_not_of("0123456789") != std::string::npos)
                throw UsageError("--limit needs a number");
            options.positionLimit = std::stoul(number);
        }
        else if (word == "--last") options.lastOnly = true;
        else if (word == "--crossings") options.crossings = true;
        else if (word == "--all") options.allPieces = true;
        else if (word.starts_with("--")) throw UsageError("unknown option " + word);
        else options.arguments.push_back(word);
    }
    return options;
}

void saveBoard(const std::filesystem::path& path, const Puzzle::Definition& definition)
{
    const std::string text = boardSketch::isBoardFile(path) ? Puzzle::fileText(Puzzle::serializeDefinition(definition))
                                               : boardSketch::write(definition);
    std::ofstream file(path, std::ios::binary);
    if (!(file << text) || !file.flush()) throw std::runtime_error("cannot write " + path.string());
}

std::string placeOf(GridPosition3 cell)
{
    return std::to_string(cell.x) + "," + std::to_string(cell.y) +
        (cell.z == 1 ? "" : " on layer " + std::to_string(cell.z));
}

// Returns whether there is nothing to put right.
bool check(std::ostream& out, const std::string& name, const Puzzle::Definition& definition, bool allPieces = false)
{
    std::vector<std::string> findings;
    bool playable = true;
    try {
        (void)Puzzle::loadFromDefinition(definition, name);
    } catch (const std::exception& error) {
        findings.push_back("cannot be played: " + std::string(error.what()));
        playable = false;
    }
    if (!makerPuzzleTiles(definition).test(static_cast<std::size_t>(TileType::End))) {
        findings.push_back("there is no goal");
        playable = false;
    }
    for (const auto& problem : MakerSession::problemsOf(definition)) {
        // Those come with numbers below.
        if (problem.kind == MakerSession::ProblemKind::HiddenPiece) continue;
        findings.push_back((problem.cell ? placeOf(*problem.cell) + ": " : "") + problem.message);
        playable = false;
    }
    for (const PieceView& piece : pieceViews(definition)) {
        if (!piece.hidden() && !allPieces) continue;
        const auto percent = [](float share) { return std::to_string(std::lround(share * 100.0f)) + "%"; };
        const bool byUnits = piece.hidden() && piece.visiblePastUnits > PieceView::hardToSee;
        findings.push_back(placeOf(piece.cell) + (piece.hidden() ? ": only " : ": ") + percent(piece.visible) + " of the " +
            boardSketch::nameOf(piece.tile) + " can be seen" +
            (byUnits ? ", until what stands in front of it moves" : ""));
        playable &= !piece.hidden() || byUnits;
    }
    for (const LooseWallDecoration& loose : looseWallDecorations(definition)) {
        findings.push_back(placeOf(loose.cell) + ": " + definition.decorations[loose.decoration].model +
            " looks like a wall, but a hero can walk through it, between here and " + placeOf(loose.beyond));
        playable = false;
    }
    out << name << ": " << (findings.empty() ? "nothing to report" : "") << '\n';
    for (const std::string& finding : findings) out << "  " << finding << '\n';
    return playable;
}

void arrangeIslands(std::ostream& out, const Options& options)
{
    const AssetManifest manifest = AssetManifest::loadFromFile(options.campaign.parent_path() / "assets" / "manifest.json");
    for (const std::string& board : options.arguments) {
        Puzzle::Definition definition = boardSketch::load(board);
        if (!boardSketch::isBoardFile(board)) throw UsageError(board + " is a drawing, which keeps no islands");
        if (!bakeBackgroundIslandsInto(definition, manifest,
                backgroundIslandSeedFromName(std::filesystem::path(board).stem().string())))
            throw std::runtime_error(board + " cannot be played, so it has no picture to put islands in");
        saveBoard(board, definition);
        const auto& islands = definition.backgroundIslands.islands;
        out << board << ": " << (islands ? islands->size() : 0) << " islands\n";
    }
}

// Returns whether the moves solve the board.
std::string keysIn(const std::string& moves)
{
    auto keys = MoveScript::parse(moves);
    if (!keys) throw UsageError("the moves can only have U D L R A G C Z S and .");
    return *std::move(keys);
}

solution::Solution readRecording(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    if (!file || !(text << file.rdbuf())) throw std::runtime_error("cannot read " + path.string());
    return solution::parse(text.str());
}

// The keys in `moves`, which can also name a recording. That may be of an older
// version of the board, as long as it still solves this one.
std::string keysFor(const Options& options, const Puzzle::Definition& definition, const std::string& moves)
{
    const std::filesystem::path path(moves);
    if (path.extension() != ".solution") return keysIn(moves);
    const auto animations = solution::loadReplayAnimationCatalog(options.campaign.parent_path() / "assets");
    auto keys = solution::keysOf(Puzzle::loadFromDefinition(definition, "board"), readRecording(path),
        animations ? &*animations : nullptr);
    if (!keys) throw std::runtime_error(moves + " does not solve this board");
    return *std::move(keys);
}

// The lines between cells that heroes, enemies and pushed things go across while a
// board is played. A leap or a slide counts for every cell on its way, and a fall for
// the heights it starts and ends at.
class Crossings {
public:
    void note(const GameState& before, const GameState& now)
    {
        const auto noteEach = [this](const auto& from, const auto& to) {
            for (std::size_t index = 0; index < std::min(from.size(), to.size()); ++index)
                noteOne(from[index].cell, to[index].cell);
        };
        noteEach(before.players, now.players);
        noteEach(before.movables, now.movables);
        noteEach(before.enemies, now.enemies);
    }

    void print(std::ostream& out) const
    {
        const auto cell = [&](const std::array<int, 3>& zyx) { out << zyx[2] << ',' << zyx[1] << ',' << zyx[0]; };
        for (const auto& [near, far] : lines_) {
            cell(near);
            out << ' ';
            cell(far);
            out << '\n';
        }
    }

private:
    void noteOne(GridPosition3 from, GridPosition3 to)
    {
        if ((from.x == to.x) == (from.y == to.y)) return;
        const GridPosition step { (to.x > from.x) - (to.x < from.x), (to.y > from.y) - (to.y < from.y) };
        for (const int z : { from.z, to.z }) {
            for (GridPosition3 cell { from.x, from.y, z }; cell.x != to.x || cell.y != to.y; cell = cell + step)
                lines_.insert(std::minmax(gridOrder(cell), gridOrder(cell + step)));
        }
    }

    std::set<std::pair<std::array<int, 3>, std::array<int, 3>>> lines_;
};

bool play(std::ostream& out, const Puzzle::Definition& definition, const std::string& moves, const Options& options)
{
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "board");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    MoveScript script(keysIn(moves));
    BoardStateDrawing drawing(puzzle, definition);

    std::string heading = "start";
    GameState before = session.state();
    GameState frameBefore = before;
    Crossings crossings;
    bool solved = false;
    const auto print = [&](bool last) {
        // What is easily missed in a drawing.
        if (heading != "start" && before == session.state()) heading += "  (nothing changed)";
        const auto& heroes = session.state().players;
        const auto dead = std::ranges::count_if(heroes, [](const auto& hero) { return hero.dead; });
        if (dead > 0) heading += dead == std::ssize(heroes) ? "  (no hero is alive)" : "  (a hero is dead)";
        const std::string text = drawing.draw(session.state());
        if (!options.crossings && (last || !options.lastOnly)) out << heading << '\n' << text << '\n';
    };
    for (;;) {
        GameplayLoop::InputFrame input;
        const auto step = script.advance(session, input);
        if (step == MoveScript::Step::Press) {
            print(false);
            before = session.state();
            heading = std::to_string(script.pressed()) + " " + script.key();
        }
        if (step == MoveScript::Step::Done) break;
        const auto result = GameplayLoop::update(puzzle, session, presentation, input, 1.0f / 60.0f, true);
        if (options.crossings) {
            crossings.note(frameBefore, session.state());
            frameBefore = session.state();
        }
        if (result.draftSolved) {
            solved = true;
            break;
        }
    }
    print(true);
    crossings.print(out);
    if (const std::string key = drawing.key(); !key.empty() && !options.crossings) out << key << '\n';
    if (script.gaveUpWaiting()) out << "Something on this board never stops moving.\n";
    out << (solved ? "Solved with " : "Not solved after ") << script.pressed() << " keys.\n";
    return solved;
}

// A tile stands for all the ways it can face.
std::string familyName(TileType tile)
{
    std::string name = boardSketch::nameOf(tile);
    const std::size_t last = name.rfind(' ');
    if (last == std::string::npos) return name;
    const std::string_view side = std::string_view(name).substr(last + 1);
    const bool faces = side == "up" || side == "down" || side == "left" || side == "right" ||
        side.starts_with("north") || side.starts_with("east") || side.starts_with("south") || side.starts_with("west");
    return faces ? name.substr(0, last) : name;
}

// Someone may be using the computer too.
unsigned workerCount()
{
    return std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
}

std::string fixed(double value)
{
    std::ostringstream text;
    text << std::fixed << std::setprecision(1) << value;
    return text.str();
}

std::string deadEnds(const BoardReport& report)
{
    return std::to_string(std::lround(100.0 * static_cast<double>(report.deadBoards) / static_cast<double>(report.boards))) + "%";
}

std::string counted(std::size_t count, const std::string& thing)
{
    return std::to_string(count) + " " + thing + (count == 1 ? "" : "s");
}

// With a sign if it is only roughly right.
std::string scoreOf(const BoardDifficulty& difficulty)
{
    return (difficulty.complete ? "" : "~") + std::to_string(std::lround(difficulty.score));
}

template <class Step>
void printSteps(std::ostream& out, const std::vector<Step>& steps)
{
    std::size_t width = 0;
    for (const Step& step : steps) width = std::max(width, step.keys.size());
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const Step& step = steps[index];
        out << std::setw(4) << index + 1 << "  " << step.keys << std::string(width - step.keys.size(), ' ');
        for (std::size_t event = 0; event < step.events.size(); ++event) out << (event == 0 ? "  " : ", ") << step.events[event];
        out << '\n';
    }
}

void printDifficulty(std::ostream& out, const BoardDifficulty& difficulty)
{
    out << "\n  difficulty " << scoreOf(difficulty) << ", where 100 is as hard as levels should be:\n"
        << "  " << counted(difficulty.actions.size(), "action") << " at least, " << difficulty.wrongWay << " of them the wrong way\n"
        << "  " << difficulty.weaving << " turns from some of the things to the others\n"
        << "  about " << std::lround(difficulty.wandering) << " actions for someone who mostly tries things out\n\n";
    printSteps(out, difficulty.actions);
}

bool solve(std::ostream& out, const std::string& name, const Puzzle::Definition& definition, const Options& options)
{
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, name);
    TaskSystem tasks(workerCount());
    constexpr std::size_t shownEndings = 10;
    BoardSolverOptions solver { .endingLimit = shownEndings, .difficulty = true, .tasks = &tasks };
    solver.positionLimit = options.positionLimit.value_or(solver.positionLimit);
    const BoardReport report = solveBoard(puzzle, solver);
    out << name << ": ";
    if (report.solvable()) {
        out << counted(static_cast<std::size_t>(*report.moves), "move") << (report.shortest ? "" : ", maybe not the fewest") << "\n  " << report.keys << '\n';
    } else {
        out << (report.impossible() ? "cannot be solved\n" : "no solution found\n");
    }
    if (!report.complete) {
        out << "  gave up after " << report.positions << " positions, so nothing is known about the rest. "
               "--limit looks at more\n";
    } else {
        if (report.solvable()) {
            out << "  " << counted(static_cast<std::size_t>(report.changes), "change") << " of the board at least\n"
                << "  luck " << fixed(report.luck) << ": changing things at random solves it once in 2^" << fixed(report.luck) << " tries\n"
                << "  " << deadEnds(report) << " dead ends: " << report.deadBoards << " of " << counted(report.boards, "board") << '\n';
        }
        out << "  " << counted(report.positions, "position") << '\n';
    }
    if (report.restless) out << "  left out moves after which something goes round for ever\n";
    if (!report.solvable()) return false;

    out << '\n';
    printSteps(out, report.steps);
    if (report.difficulty) printDifficulty(out, *report.difficulty);
    if (report.endingCount > 0) out << "\n  " << counted(report.endingCount, "way") << " for the board to be in the end"
        << (report.complete ? ":\n" : ", as far as it was looked at:\n");
    for (const BoardEnding& ending : report.endings) {
        out << "  " << std::setw(4) << counted(static_cast<std::size_t>(ending.moves), "move") << "  ";
        for (std::size_t index = 0; index < ending.things.size(); ++index) out << (index == 0 ? "" : ", ") << ending.things[index];
        out << (ending.things.empty() ? "as it was" : "") << "\n              " << ending.keys << '\n';
    }
    if (report.endingCount > report.endings.size()) out << "  and more\n";
    std::ostringstream played;
    if (!play(played, definition, report.keys, { .lastOnly = true }))
        throw std::runtime_error("the game does not agree that this solves the board");
    return true;
}

// Solves each board on one worker, with any trouble in place of a report.
struct Answer {
    std::optional<BoardReport> report;
    std::string trouble;
};

// `known` finds a solution of the board with this index, on any thread.
std::vector<Answer> solveAll(const std::vector<Puzzle::Definition>& boards, const BoardSolverOptions& options,
    const std::function<std::string(std::size_t)>& known = {})
{
    std::vector<Answer> answers(boards.size());
    TaskSystem tasks(workerCount());
    tasks.parallelFor(boards.size(), 1, [&](std::size_t begin, std::size_t end) {
        for (std::size_t index = begin; index < end; ++index) {
            try {
                BoardSolverOptions one = options;
                if (known) one.knownSolution = [&known, index] { return known(index); };
                answers[index].report = solveBoard(Puzzle::loadFromDefinition(boards[index], "board"), one);
            } catch (const std::exception& error) {
                answers[index].trouble = error.what();
            }
        }
    });
    return answers;
}

// Many boards keep many positions in memory at once.
constexpr std::size_t manyBoardsLimit = 100'000;

void rate(std::ostream& out, const Options& options)
{
    std::vector<Puzzle::Definition> boards;
    for (const std::string& board : options.arguments) boards.push_back(boardSketch::load(board));
    const auto answers = solveAll(boards,
        { .positionLimit = options.positionLimit.value_or(manyBoardsLimit), .endingLimit = 1, .difficulty = true });
    out << "difficulty  actions  moves  changes  luck  dead ends  ways  positions  board\n";
    for (std::size_t index = 0; index < answers.size(); ++index) {
        const auto& report = answers[index].report;
        const std::string& name = options.arguments[index];
        if (!report) {
            out << name << ": " << answers[index].trouble << '\n';
            continue;
        }
        const bool rated = report->complete && report->solvable();
        const auto& difficulty = report->difficulty;
        out << std::setw(10) << (difficulty ? scoreOf(*difficulty) : "-")
            << std::setw(9) << (difficulty ? std::to_string(difficulty->actions.size()) : "-")
            << std::setw(7) << (report->solvable() ? (report->shortest ? "" : "~") + std::to_string(*report->moves)
                                   : report->impossible() ? "none" : "?")
            << std::setw(9) << (rated ? std::to_string(report->changes) : "-")
            << std::setw(6) << (rated ? fixed(report->luck) : "-")
            << std::setw(11) << (rated ? deadEnds(*report) : "-")
            << std::setw(6) << (rated ? std::to_string(report->endingCount) : "-")
            << std::setw(11) << std::to_string(report->positions) + (report->complete ? "" : "+") << "  " << name << '\n';
    }
}

// A board with something taken away or replaced.
struct Variant {
    std::string what;
    bool wall = false;     // one wall less
    bool byAWall = false;  // a wall in place of a piece
    Puzzle::Definition board;
};

std::vector<Variant> variantsOf(const Puzzle::Definition& definition)
{
    std::vector<Variant> variants;
    const auto add = [&](std::string what, auto&& change, bool wall = false, bool byAWall = false) {
        PuzzleEditor editor;
        editor.setHistoryLimits({ .maxRecords = 0, .maxBytes = 0 });
        editor.loadDraft(definition);
        change(editor);
        variants.push_back({ std::move(what), wall, byAWall, editor.documentDefinition() });
    };
    // Where each kind of thing is, by its name.
    std::map<std::string, std::vector<GridPosition3>> kinds;
    std::map<std::string, std::vector<GridPosition3>> floors;
    std::vector<GridPosition3> heroes;
    for (int z = 0; std::cmp_less(z, definition.layers.size()); ++z) {
        const auto& rows = definition.layers[static_cast<std::size_t>(z)];
        for (int y = 0; std::cmp_less(y, rows.size()); ++y) {
            for (int x = 0; std::cmp_less(x, rows[static_cast<std::size_t>(y)].size()); ++x) {
                const GridPosition3 cell { x, y, z };
                const TileType tile = Puzzle::authoredTile(definition.layers, cell);
                if (tileTypeIsPlayerStart(tile)) heroes.push_back(cell);
                if (tile == TileType::Air || tile == TileType::End || tileTypeIsPlayerStart(tile)) continue;
                if (z == 0) {
                    if (!tileTypeIsGround(tile)) floors[familyName(tile)].push_back(cell);
                    continue;
                }
                const bool wall = tileTypeIsWall(tile) || tileTypeIsGround(tile);
                const std::string name = familyName(tile) + " " + placeOf(cell);
                add(name, [&](PuzzleEditor& editor) { (void)editor.setCell(cell, TileType::Air); }, wall);
                if (wall) continue;
                add(name, [&](PuzzleEditor& editor) { (void)editor.setCell(cell, TileType::Wall); }, false, true);
                kinds[familyName(tile)].push_back(cell);
            }
        }
    }
    const auto everywhere = [&](const std::vector<GridPosition3>& cells, TileType tile) {
        return [&cells, tile](PuzzleEditor& editor) {
            for (const GridPosition3 cell : cells) (void)editor.setCell(cell, tile);
        };
    };
    for (const auto& [name, cells] : kinds) {
        if (cells.size() > 1) add("every " + name, everywhere(cells, TileType::Air));
    }
    for (const auto& [name, cells] : floors) add("any " + name + ", with ground instead", everywhere(cells, TileType::Ground));
    // The paladin only pushes, so this shows whether what a hero can do matters.
    add("what its heroes can do, all being paladins", [&](PuzzleEditor& editor) {
        editor.setCharacter(CharacterType::Rogue);
        everywhere(heroes, startTileForCharacter(CharacterType::Rogue))(editor);
    });
    if (variants.back().board == definition) variants.pop_back();
    for (const auto& fence : definition.fences)
        add("fence " + placeOf(fence.cell), [&](PuzzleEditor& editor) { (void)editor.eraseFence(fence); });
    return variants;
}

void listNeeds(std::ostream& out, const std::string& name, const Puzzle::Definition& definition, const Options& options)
{
    const std::vector<Variant> variants = variantsOf(definition);
    std::vector<Puzzle::Definition> boards { definition };
    for (const Variant& variant : variants) boards.push_back(variant.board);
    const auto answers = solveAll(
        boards, { .positionLimit = options.positionLimit.value_or(manyBoardsLimit), .endingLimit = 1 });
    if (!answers[0].report) throw std::runtime_error(answers[0].trouble);
    const BoardReport& whole = *answers[0].report;
    if (!whole.complete) throw std::runtime_error("the board has too many positions. --limit looks at more");
    if (!whole.solvable()) throw std::runtime_error("the board cannot be solved as it is");
    const auto numbers = [](const BoardReport& report) {
        return counted(static_cast<std::size_t>(*report.moves), "move") + ", " +
            counted(static_cast<std::size_t>(report.changes), "change") + ", luck " + fixed(report.luck);
    };
    out << name << ": " << numbers(whole) << '\n';
    std::string idleWalls;
    for (std::size_t index = 0; index < variants.size(); ++index) {
        const Variant& variant = variants[index];
        const auto& report = answers[index + 1].report;
        // Half a pair of portals is no board.
        if (!report) continue;
        const bool same = report->complete && report->moves == whole.moves && report->changes == whole.changes;
        const bool solvable = report->solvable();
        if (variant.wall && same) idleWalls += (idleWalls.empty() ? "" : "; ") + variant.what;
        // Most walls are needed, and so is almost everything not to be a wall.
        if ((variant.wall && (same || !solvable)) || (variant.byAWall && !solvable)) continue;
        out << (variant.byAWall ? "  with a wall for " : "  without ") << variant.what << ": "
            << (!solvable ? (report->impossible() ? "cannot be solved" : "no solution found, but it is not certain")
                    : same ? "no difference" : !report->complete ? (report->shortest ? "" : "at most ") + counted(static_cast<std::size_t>(*report->moves), "move")
                    : numbers(*report)) << '\n';
    }
    if (!idleWalls.empty()) out << "  makes no difference if it is gone: " << idleWalls << '\n';
}

MakerDraftStore draftStore(const Options& options)
{
    const auto root = options.drafts.empty()
        ? SaveStore::preferencePath("Sokoban3D", "Sokoban3D") / "maker-drafts" : options.drafts;
    if (!std::filesystem::is_directory(root)) throw std::runtime_error("there is no folder " + root.string());
    return MakerDraftStore(root);
}

void save(std::ostream& out, const Options& options, const std::string& name, const Puzzle::Definition& board)
{
    const MakerDraftStore store = draftStore(options);
    const auto taken = store.findPuzzleByName(name);
    if (taken && options.replaces.empty())
        throw std::runtime_error("the Maker already has a level called '" + name + "'");
    if (!taken && !options.replaces.empty())
        throw std::runtime_error("the Maker has no level called '" + name + "'");
    if (taken && store.loadById(taken->id) != boardSketch::load(options.replaces))
        throw std::runtime_error("'" + name + "' was edited since " + options.replaces + ", so it is left alone");
    const auto saved = taken ? store.saveById(taken->id, board) : store.save(name, board);
    if (store.loadById(saved.id) != board) throw std::runtime_error("'" + name + "' did not save correctly");
    out << (taken ? "Replaced '" : "Added '") << name << "' in the Maker.\n";
}

// Recordings help with levels that are too large to search.
std::string recordedKeys(
    const Options& options, const std::string& name, const Puzzle::Definition& definition, const AnimationCatalog* animations)
{
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, name);
    for (const auto& recording : solution::findRecordings(options.solutions, definition, name)) {
        if (auto keys = solution::keysOf(puzzle, recording, animations)) return *std::move(keys);
    }
    return {};
}

void rank(std::ostream& out, const Options& options)
{
    const MakerDraftStore store = draftStore(options);
    std::vector<std::string> names = options.arguments;
    if (names.empty()) {
        for (const auto& saved : store.listPuzzles()) names.push_back(saved.name);
    }
    const auto animations = solution::loadReplayAnimationCatalog(options.campaign.parent_path() / "assets");
    std::vector<Puzzle::Definition> boards;
    for (const std::string& name : names) boards.push_back(store.load(name));
    const auto answers = solveAll(
        boards, { .positionLimit = options.positionLimit.value_or(manyBoardsLimit), .difficulty = true },
        [&](std::size_t index) { return recordedKeys(options, names[index], boards[index], animations ? &*animations : nullptr); });
    const auto difficultyAt = [&](std::size_t index) -> const BoardDifficulty* {
        const auto& report = answers[index].report;
        return report && report->difficulty ? &*report->difficulty : nullptr;
    };
    std::vector<std::size_t> order(names.size());
    std::iota(order.begin(), order.end(), std::size_t { 0 });
    std::ranges::stable_sort(order, std::greater {}, [&](std::size_t index) {
        return difficultyAt(index) ? difficultyAt(index)->score : -1.0;
    });
    out << "difficulty  actions  wrong way  weaving  wandering  moves  level\n";
    for (const std::size_t index : order) {
        const BoardDifficulty* difficulty = difficultyAt(index);
        if (!difficulty) {
            out << std::setw(10) << '?' << "  " << names[index] << ": "
                << (answers[index].report ? "no solution found" : answers[index].trouble) << '\n';
            continue;
        }
        const BoardReport& report = *answers[index].report;
        out << std::setw(10) << scoreOf(*difficulty) << std::setw(9) << difficulty->actions.size() << std::setw(11) << difficulty->wrongWay
            << std::setw(9) << difficulty->weaving << std::setw(11) << std::lround(difficulty->wandering)
            << std::setw(7) << (report.shortest ? "" : "~") + std::to_string(report.moves.value_or(0)) << "  " << names[index] << '\n';
    }
}

// The frames in which the moves solve the board, or none.
std::vector<solution::TimedFrame> framesOf(
    const Puzzle::Definition& definition, const std::string& keys, const AnimationCatalog* animations)
{
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "board");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.setAnimationCatalog(animations);
    presentation.resetEntities(session.state());
    MoveScript script(keys);
    std::vector<solution::TimedFrame> frames;
    for (;;) {
        solution::TimedFrame frame { .input = {}, .elapsedSeconds = 1.0f / 60.0f };
        if (script.advance(session, frame.input) == MoveScript::Step::Done) return {};
        frames.push_back(frame);
        if (GameplayLoop::update(puzzle, session, presentation, frame.input, frame.elapsedSeconds, true).draftSolved)
            return frames;
    }
}

void record(std::ostream& out, const Options& options, const std::string& name, const std::string& moves)
{
    const auto definition = draftStore(options).load(name);
    const auto loaded = solution::loadReplayAnimationCatalog(options.campaign.parent_path() / "assets");
    const AnimationCatalog* animations = loaded ? &*loaded : nullptr;
    std::vector<solution::TimedFrame> frames;
    // A recording that solves the level keeps its timing, which can matter.
    if (const std::filesystem::path path(moves); path.extension() == ".solution") {
        frames = readRecording(path).run.frames;
        if (!solution::recordTimed(Puzzle::loadFromDefinition(definition, name), definition, frames, name, animations).solved)
            frames.clear();
    }
    if (frames.empty()) frames = framesOf(definition, keysFor(options, definition, moves), animations);
    if (frames.empty()) throw std::runtime_error("these moves do not solve '" + name + "'");
    const auto changes = solution::reconcileStore(options.campaign, options.solutions,
        solution::SolveToStore { .name = name, .definition = definition, .frames = std::move(frames) });
    using Kind = solution::StoreChange::Kind;
    for (const auto& change : changes) {
        if (change.kind == Kind::NotRecorded) throw std::runtime_error(change.message);
        if (change.kind == Kind::Saved) out << "Recorded a solution of '" << name << "' with " << change.inputCount << " keys.\n";
        if (change.kind == Kind::KeptExisting)
            out << "'" << name << "' already has a solution with " << change.inputCount << " keys.\n";
    }
}

// Returns whether every level has a recording that solves it.
bool writeRoute(std::ostream& out, const Options& options, const std::filesystem::path& campaign, const std::filesystem::path& folder)
{
    const auto animations = solution::loadReplayAnimationCatalog(options.campaign.parent_path() / "assets");
    const auto recordings = solution::shortestRecordings(options.solutions);
    const auto write = [](const std::filesystem::path& path, const std::string& text) {
        std::ofstream file(path, std::ios::binary);
        if (!(file << text) || !file.flush()) throw std::runtime_error("cannot write " + path.string());
    };
    std::filesystem::create_directories(folder);
    SolutionRoute route { .name = "check", .puzzles = {} };
    const auto puzzles = loadPuzzleCatalog(campaign).puzzles;
    for (const auto& entry : puzzles) {
        const auto report = [&](std::string_view trouble) {
            out << "puzzle " << entry.id.value << " '" << entry.name << "': " << trouble << '\n';
        };
        const auto definition = Puzzle::loadDefinitionFromFile(entry.path);
        const auto found = recordings.find(solution::puzzleDigest(definition));
        if (found == recordings.end()) {
            report("no solution is recorded");
            continue;
        }
        const auto replay = solution::replay(
            Puzzle::loadFromDefinition(definition, entry.name), found->second, animations ? &*animations : nullptr);
        if (!replay.passed) {
            report(replay.message);
            continue;
        }
        write(folder / solution::fileNameFor(entry.id), solution::serialize(found->second));
        route.puzzles.push_back(entry.id);
    }
    if (route.puzzles.empty()) throw std::runtime_error("no level has a solution that works");
    write(folder / "route.json", serializeSolutionRoute(route));
    out << route.puzzles.size() << " of " << counted(puzzles.size(), "level") << " can be checked with "
        << (folder / "route.json").string() << '\n';
    return route.puzzles.size() == puzzles.size();
}

// Tiles that play the same are one here, whatever they look like.
MakerPuzzleTiles playedTiles(MakerPuzzleTiles tiles)
{
    for (const auto& definition : tileTypeDefinitions()) {
        const TileType tile = definition.type;
        const TileType played = tileTypeIsWall(tile) ? TileType::Wall
            : tileTypeIsGround(tile) ? TileType::Ground : tile;
        if (played == tile || !tiles.test(static_cast<std::size_t>(tile))) continue;
        tiles.reset(static_cast<std::size_t>(tile));
        tiles.set(static_cast<std::size_t>(played));
    }
    return tiles;
}

void printTileUsage(std::ostream& out, const Options& options, std::span<const std::string> wanted)
{
    std::vector<MakerTileGraph::Puzzle> puzzles;
    const auto add = [&](const std::string& name, const Puzzle::Definition& definition) {
        puzzles.push_back({ {}, name, playedTiles(makerPuzzleTiles(definition)) });
    };
    for (const auto& entry : loadPuzzleCatalog(options.campaign).puzzles)
        add(entry.name, Puzzle::loadDefinitionFromFile(entry.path));
    const std::size_t shipped = puzzles.size();
    const MakerDraftStore store = draftStore(options);
    for (const auto& saved : store.listPuzzles()) {
        // The Maker has a copy of each shipped level.
        if (!saved.defaultPuzzle) add(saved.name, store.loadById(saved.id));
    }
    MakerTileGraph graph;
    graph.build(puzzles, playedTiles(MakerTileGraph::allTiles()));
    const auto nodes = graph.nodes();
    for (const std::string& name : wanted) {
        if (!contains(nodes, name, [](const auto& node) { return familyName(node.tile); }))
            throw UsageError("there is no tile called '" + name + "'");
    }

    out << shipped << " shipped levels and " << puzzles.size() - shipped << " others in the Maker\n";
    for (std::size_t node = 0; node < nodes.size(); ++node) {
        const std::string name = familyName(nodes[node].tile);
        if (!wanted.empty() && !contains(wanted, name)) continue;
        out << '\n' << name << ": " << nodes[node].puzzles << (nodes[node].puzzles == 1 ? " level\n" : " levels\n");
        std::string together;
        std::string never;
        for (const auto& pair : graph.pairs()) {
            if (pair.from != node && pair.to != node) continue;
            const std::string other = familyName(nodes[pair.from == node ? pair.to : pair.from].tile);
            if (pair.puzzles == 0) never += (never.empty() ? "" : ", ") + other;
            else together += (together.empty() ? "" : ", ") + other + " " + std::to_string(pair.puzzles);
        }
        // The full list is long, so it is only for those asked about.
        if (!wanted.empty() && !together.empty()) out << "  with " << together << '\n';
        if (!never.empty()) out << "  never with " << never << '\n';
    }
}

int run(std::span<const std::string> words, std::ostream& out)
{
    if (words.empty()) throw UsageError("which command?");
    const std::string command = words[0];
    const Options options = parseOptions(words.subspan(1));
    const auto& arguments = options.arguments;
    const auto needs = [&](std::size_t count) {
        if (arguments.size() != count)
            throw UsageError(command + " needs " + std::to_string(count) + " arguments");
    };
    if (command == "make") {
        needs(2);
        if (!boardSketch::isBoardFile(arguments[1])) throw UsageError("a board's file ends in .scr");
        const auto definition = boardSketch::load(arguments[0]);
        saveBoard(arguments[1], definition);
        return check(out, arguments[1], definition) ? 0 : 1;
    }
    if (command == "show") {
        needs(1);
        out << boardSketch::write(boardSketch::load(arguments[0]));
    } else if (command == "check") {
        if (arguments.empty()) throw UsageError("check needs a board");
        bool playable = true;
        for (const std::string& board : arguments) playable &= check(out, board, boardSketch::load(board), options.allPieces);
        return playable ? 0 : 1;
    } else if (command == "islands") {
        if (arguments.empty()) throw UsageError("islands needs a board");
        arrangeIslands(out, options);
    } else if (command == "play") {
        needs(2);
        const auto board = boardSketch::load(arguments[0]);
        (void)play(out, board, keysFor(options, board, arguments[1]), options);
    } else if (command == "solve") {
        needs(1);
        return solve(out, arguments[0], boardSketch::load(arguments[0]), options) ? 0 : 1;
    } else if (command == "rate") {
        if (arguments.empty()) throw UsageError("rate needs a board");
        rate(out, options);
    } else if (command == "rank") {
        rank(out, options);
    } else if (command == "needs") {
        needs(1);
        listNeeds(out, arguments[0], boardSketch::load(arguments[0]), options);
    } else if (command == "list") {
        needs(0);
        for (const auto& saved : draftStore(options).listPuzzles())
            out << saved.name << (saved.defaultPuzzle ? "  (shipped)" : "") << '\n';
    } else if (command == "export") {
        needs(2);
        saveBoard(arguments[1], draftStore(options).load(arguments[0]));
    } else if (command == "save") {
        needs(2);
        save(out, options, arguments[0], boardSketch::load(arguments[1]));
    } else if (command == "record") {
        needs(2);
        record(out, options, arguments[0], arguments[1]);
    } else if (command == "demo") {
        needs(2);
        const DemoList list = loadDemoList(arguments[0], true);
        writeDemoCampaign(list, draftStore(options), arguments[1],
            options.build.empty() ? std::format("{:%F}", std::chrono::floor<std::chrono::days>(
                std::chrono::system_clock::now())) : options.build);
        out << "Wrote " << counted(list.levelCount(), "level") << " in "
            << counted(list.groups.size(), "group") << " to " << arguments[1] << '\n';
    } else if (command == "route") {
        needs(2);
        return writeRoute(out, options, arguments[0], arguments[1]) ? 0 : 1;
    } else if (command == "usage") {
        printTileUsage(out, options, arguments);
    } else {
        throw UsageError("there is no command '" + command + "'");
    }
    return 0;
}

} // namespace

int runLevelTool(std::span<const std::string> words, std::ostream& out)
{
    try {
        return run(words, out);
    } catch (const UsageError& error) {
        out << error.what() << "\n\n" << help;
        return 2;
    } catch (const std::exception& error) {
        out << "error: " << error.what() << '\n';
        return 1;
    }
}

} // namespace sokoban
