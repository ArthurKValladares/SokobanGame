#pragma once

#include "engine/Rules.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// Keeps millions of positions in little memory, for the solver (see
// BoardSolver.hpp). A state is split into its layout, which is everything but
// the heroes, and its heroes. There are far fewer of each than of states.
namespace sokoban {

// Lists of words without repeats, numbered in the order they came.
class PackedLists {
public:
    using Word = std::uint16_t;
    static constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();

    [[nodiscard]] std::uint32_t find(std::span<const Word> words) const;
    // The number it has or gets.
    std::uint32_t add(std::span<const Word> words);
    [[nodiscard]] std::span<const Word> operator[](std::uint32_t index) const;
    [[nodiscard]] std::size_t size() const { return ends_.size(); }

private:
    [[nodiscard]] std::size_t slotOf(std::span<const Word> words) const;

    std::vector<Word> words_;
    std::vector<std::size_t> ends_;
    // By hash, at most half full.
    std::vector<std::uint32_t> slots_;
};

// Turns states into words and back. A unit is four words: its place, and which
// kind it is. Kinds are told apart by the game's own ==, as is everything that
// is not a unit, so nothing about a state can be forgotten here.
class StatePacker {
public:
    using Words = std::vector<PackedLists::Word>;

    // False if there is a kind that `learn` was not given yet. The layout is
    // taken from a state with heroes, which is as before afterwards.
    [[nodiscard]] bool packLayout(GameState& state, Words& words) const;
    [[nodiscard]] bool packHeroes(const std::vector<GameState::Player>& heroes, Words& words) const;
    void learn(GameState& state);

    // Leaves the heroes of `state` alone.
    void unpackLayout(std::span<const PackedLists::Word> words, GameState& state) const;
    void unpackHeroes(std::span<const PackedLists::Word> words, std::vector<GameState::Player>& heroes) const;

private:
    [[nodiscard]] std::optional<std::uint32_t> findRest(const GameState& rest) const;

    std::vector<GameState::Movable> things_;
    std::vector<GameState::Player> heroes_;
    std::vector<GameState> rests_;
    std::unordered_multimap<std::uint64_t, std::uint32_t> restsByHash_;
};

// Finds a position by the numbers of its layout and of its heroes. All that
// share a layout are close together in memory, as they are mostly needed
// together. Many threads can look at once, but only while none adds.
class PositionIndex {
public:
    static constexpr std::uint32_t none = PackedLists::none;

    [[nodiscard]] std::uint32_t find(std::uint32_t layout, std::uint32_t heroes) const;
    // Only if it is not there yet.
    void add(std::uint32_t layout, std::uint32_t heroes, std::uint32_t position);

private:
    struct Slot {
        std::uint32_t heroes = none;
        std::uint32_t position = none;
    };
    // By hash, at most three quarters full.
    struct Table {
        std::vector<Slot> slots;
        std::uint32_t used = 0;

        [[nodiscard]] std::size_t slotOf(std::uint32_t heroes) const;
    };

    std::vector<Table> tables_;
};

} // namespace sokoban
