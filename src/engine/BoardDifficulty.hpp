#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// How hard a board is for a person, for whoever designs levels. BoardSolver finds
// what is measured here. docs/level-design.md says where the measures come from
// and how far to trust them.
namespace sokoban {

// One thing a player does: to push something along a line, however far, to take
// something along without letting go, whichever way, or to walk somewhere for its own
// sake. The walk to where a push begins belongs to the push.
struct BoardAction {
    // Something else than the hero that it moved, turned or used up.
    struct Effect {
        // The same number for the same thing in all actions.
        std::size_t thing = 0;
        // How many cells it was from where it is in the end, before and after.
        int before = 0;
        int after = 0;
    };

    std::string keys;
    // For whoever reads a solution.
    std::vector<std::string> events;
    // Empty for a walk.
    std::vector<Effect> effects;
};

// The boards a player can make, each with those that one more action leads to.
struct BoardChoices {
    static constexpr int never = -1;

    // The end of each board's part of `next`.
    std::vector<std::size_t> ends;
    std::vector<std::uint32_t> next;
    // How many actions each is from a solved one.
    std::vector<int> left;
    std::uint32_t start = 0;

    [[nodiscard]] std::span<const std::uint32_t> from(std::uint32_t board) const;
};

struct BoardDifficulty {
    // A solution with the fewest actions there can be. It may take more keys than
    // the shortest one.
    std::vector<BoardAction> actions;
    std::string keys;

    // How many of them take things further from where they have to end up.
    int wrongWay = 0;
    // How often the player has to turn from one half of the things to the other, for
    // the fair split that needs it least. Little if the level falls apart into two
    // that can be solved one after the other.
    int weaving = 0;
    // How many actions someone needs who mostly tries things out.
    double wandering = 0.0;
    // Whether all there is was looked at. If not, only what is near a solution was.
    bool complete = true;

    // All of it in one number. 100 is as hard as New 21 to 25 are on average, which
    // the owner called about as hard as levels should be.
    double score = 0.0;
};

[[nodiscard]] int wrongWayActions(std::span<const BoardAction> actions);
[[nodiscard]] int weavingOf(std::span<const BoardAction> actions);
[[nodiscard]] double wanderingOf(const BoardChoices& choices);
// From the rest.
[[nodiscard]] double difficultyScore(const BoardDifficulty& difficulty);

} // namespace sokoban
