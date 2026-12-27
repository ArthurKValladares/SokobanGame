#pragma once

#include "engine/BoardDifficulty.hpp"
#include "engine/BoardMover.hpp"
#include "engine/Puzzle.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Finds the shortest solution of a board and measures how hard it is, for
// whoever designs levels. docs/level-tools.md says what the numbers mean. The
// game does not have this: only the level tool and its tests link it.
namespace sokoban {

class TaskSystem;

// A solution is a list of these: a walk, and what it changes on the board.
struct BoardChange {
    std::string keys;
    std::vector<std::string> events;
};

// A way for the board to be when the level is solved, which needs all of
// `things` and nothing more. Where something is that only had to be moved out of
// the way does not matter. A level that is meant to have one solution but has two
// of these can be cheated.
struct BoardEnding {
    // Such as "crystal at 3,4,2" or "rock gone". Empty if nothing has to change.
    std::vector<std::string> things;
    // The shortest solution that ends like this, though maybe with more moved.
    int moves = 0;
    std::string keys;
};

struct BoardReport {
    // Whether every position was looked at. If not, there may be a solution
    // though none was found, and what is about boards is left out.
    bool complete = true;
    // If not, a shorter solution may exist. Only of boards that are not complete.
    bool shortest = true;
    // Moves were left out after which a belt or a stream goes round for ever.
    // A solution may need one of them, with the next move at the right time.
    bool restless = false;
    // Where everything can be, heroes included, as far as it was looked at.
    std::size_t positions = 0;

    // The shortest solution, and its keys for MoveScript.
    std::optional<int> moves;
    std::string keys;
    std::vector<BoardChange> steps;

    // The shortest first. Only of what was looked at.
    std::vector<BoardEnding> endings;
    // How many there are, as `endings` has a limit.
    std::size_t endingCount = 0;

    // The rest is about boards: positions that differ in more than where the
    // heroes are, or between which no walk leads.
    std::size_t boards = 0;
    // Those from which the level cannot be solved any more.
    std::size_t deadBoards = 0;
    // The fewest changes of the board that solve it.
    int changes = 0;
    // A player who changes the board at random gets there once in 2^luck.
    double luck = 0.0;

    // Only if it was asked for and there is a solution.
    std::optional<BoardDifficulty> difficulty;

    [[nodiscard]] bool solvable() const { return moves.has_value(); }
    // Whether it is certain that there is no solution.
    [[nodiscard]] bool impossible() const { return !moves && complete && !restless; }
};

struct BoardSolverOptions {
    // How many positions to look at in order, which finds a shortest solution. If
    // there is none among them, as many again to look for any solution.
    std::size_t positionLimit = 1'000'000;
    // How many endings to describe. They are only counted if there may be any.
    std::size_t endingLimit = 0;
    // Whether to work out how hard it is for a person, which takes longer.
    bool difficulty = false;
    // Asked for keys for MoveScript that solve it if the board is too large to find
    // any. May return none.
    std::function<std::string()> knownSolution = {};
    // Works on many positions at once, if there are workers.
    TaskSystem* tasks = nullptr;
};

// Throws std::runtime_error for a board with a robot, which never rests.
[[nodiscard]] BoardReport solveBoard(const Puzzle& puzzle, const BoardSolverOptions& options = {});

} // namespace sokoban
