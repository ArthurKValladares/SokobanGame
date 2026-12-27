#pragma once

#include "engine/MoveScript.hpp"
#include "engine/Solution.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Shows a recorded solution to someone.
namespace sokoban::solution {

// The keys, as MoveScript has them, that solve the puzzle the way the recording
// does, without what the player took back, started over, or walked in vain.
//
// The recording may be of an earlier version of the puzzle, as long as it still
// solves this one. There is no answer when it does not, or when the board never
// comes to rest, so that it matters when each key is pressed.
[[nodiscard]] std::optional<std::string> keysOf(const Puzzle& puzzle,
    const Solution& solution, const AnimationCatalog* animations = nullptr);

// Plays a board in place of the player, move by move or all the way, and takes
// it to any point of the solution.
class Playback {
public:
    // What it is shown on. Always the same one, at its start to begin with.
    struct Board {
        const Puzzle& puzzle;
        GameplaySession& session;
        GameplayPresentation& presentation;
    };

    // Nothing if the recording does not solve the puzzle. Starts out playing.
    [[nodiscard]] static std::optional<Playback> of(const Puzzle& puzzle,
        Solution solution, const AnimationCatalog* animations = nullptr);

    // A key for each move, as MoveScript has them.
    [[nodiscard]] std::string_view moves() const { return moves_; }
    // How many of them the board shows, or is about to.
    [[nodiscard]] std::size_t made() const { return made_; }
    [[nodiscard]] bool playing() const { return playing_; }

    // Call once a frame, before the board is updated. Replaces what the player
    // pressed, and how much time passes for the board if that matters.
    void advance(Board board, GameplayLoop::InputFrame& input, float& seconds);

    // These return whether the board was put somewhere at once, so that what
    // flies around on it is out of date.

    // Goes on from here, or from the start if this is the end.
    bool play(Board board);
    void pause() { playing_ = false; }
    // The rest pause, too. A step is shown as it happens, and so is a step back,
    // the other way round. One that is asked for while another still goes on
    // ends that one at once.
    bool stepForward(Board board);
    bool stepBack(Board board);
    bool show(Board board, std::size_t made);

private:
    // Where a board stands when a move begins.
    struct Position {
        GameState state;
        EntityId hero = invalidEntityId;

        bool operator==(const Position&) const = default;
    };
    // The moves of a solution, and where the board stands before each of them
    // and after the last.
    struct Moves {
        std::string keys;
        std::vector<Position> positions;
    };
    // Presses each key once the board has come to rest.
    struct Script {
        std::vector<Position> positions;
        MoveScript keys;
        enum class Step : uint8_t { None, Press, TakeBack, TakingBack } step = Step::None;
    };
    // The recording itself, for a board that never comes to rest.
    struct Recording {
        std::vector<TimedFrame> frames;
        // The frame on which each move begins.
        std::vector<std::size_t> starts;
        std::size_t next = 0;
        float waited = 0.0f;
        // Where a step ends.
        std::optional<std::size_t> stop;

        [[nodiscard]] std::size_t frameAfter(std::size_t moves) const;
    };

    Playback(std::string moves, std::variant<Script, Recording> source)
        : source_(std::move(source))
        , moves_(std::move(moves))
    {
    }

    friend std::optional<std::string> keysOf(const Puzzle&, const Solution&, const AnimationCatalog*);
    [[nodiscard]] static std::optional<Moves> withoutDetours(const Puzzle& puzzle, const std::string& keys,
        bool headingsMatter, const AnimationCatalog* animations);
    [[nodiscard]] static std::optional<Moves> movesOf(
        const Puzzle& puzzle, const std::string& pressed, const AnimationCatalog* animations);

    void advanceScript(Board board, GameplayLoop::InputFrame& input);
    void advanceRecording(GameplayLoop::InputFrame& input, float& seconds);
    // Whether the board stands where made() says, with nothing under way.
    [[nodiscard]] bool settled(Board board) const;
    void put(Board board, std::size_t made);

    std::variant<Script, Recording> source_;
    std::string moves_;
    std::size_t made_ = 0;
    bool playing_ = true;
};

} // namespace sokoban::solution
