#pragma once

#include "engine/Puzzle.hpp"
#include "engine/Rules.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Makes the moves of the solver (see BoardSolver.hpp), and says which positions
// are the same to it.
namespace sokoban {

class GameplaySession;

// What a player presses at a moment of rest. The key is one of MoveScript's:
// U D L R walk, A activates and G handles a gem.
struct BoardMove {
    char key = ' ';
    // The hero that walks or handles the gem.
    EntityId hero = invalidEntityId;
};

[[nodiscard]] std::optional<MoveDirection> directionOf(BoardMove move);

// Whether this thing does something else when it is turned.
[[nodiscard]] bool hasDirection(TileType tile);

// Plays one move with the game's own rules, until everything rests again.
class BoardMover {
public:
    explicit BoardMover(const Puzzle& puzzle);

    // The board at rest before the first move.
    [[nodiscard]] std::optional<GameState> start() const;
    // Nothing if the board never comes to rest again.
    [[nodiscard]] std::optional<GameState> after(const GameState& state, BoardMove move) const;
    // The moves worth trying. Some may do nothing.
    [[nodiscard]] std::vector<BoardMove> moves(const GameState& state) const;

    // A state without what cannot matter any more, such as which of two equal
    // rocks is where. States that are the same like this play the same.
    [[nodiscard]] GameState played(const GameState& state) const;

    // Most moves are steps over plain ground with nothing near that could take
    // notice. This says where such a step leads, and nothing if the rules have to
    // be asked. It is the hero's own cell if the step leads to no other position,
    // as there is a wall or the hero would drown. Now and then it asks the rules
    // all the same, and throws std::logic_error if they disagree.
    [[nodiscard]] std::optional<GridPosition3> plainStep(
        const GameState& state, std::size_t hero, MoveDirection direction) const;
    // Presses a key in a game, or none, and waits until everything rests.
    // Nothing if that never happens.
    static std::optional<GameState> playUntilRest(const Puzzle& puzzle, GameplaySession& session, char key);

    // Whether anything can ever depend on where a hero looks.
    [[nodiscard]] bool headingsMatter() const { return headingsMatter_; }
    // Whether the activate key may do something. If not, it surely does nothing.
    [[nodiscard]] bool mayActivate(const GameState& state) const;

private:
    enum class Floor : std::uint8_t { Other, Plain, Wall, Water };

    [[nodiscard]] Floor floorAt(GridPosition3 cell) const;
    // Whether a witch there may have something to change places with.
    [[nodiscard]] bool seesSomething(const GameState& state, GridPosition3 from, MoveDirection direction) const;
    void checkPlainStep(const GameState& state, std::size_t hero, MoveDirection direction, Floor to) const;

    const Puzzle& puzzle_;
    bool headingsMatter_ = false;
    bool canActivate_ = false;
    bool onlyMirrorsActivate_ = false;
    // One for each cell of the board, or none if no step is ever plain.
    std::vector<Floor> floors_;
    mutable std::atomic<std::uint32_t> plainSteps_ = 0;
};

} // namespace sokoban
