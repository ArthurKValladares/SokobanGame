#include "engine/BoardSolver.hpp"

#include "engine/BoardPositions.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Lookup.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <queue>
#include <ranges>
#include <span>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace sokoban {
namespace {

// More positions than this take too much memory once every move is recorded.
constexpr std::size_t difficultyLimit = 1'000'000;

int cellsBetween(GridPosition3 one, GridPosition3 other)
{
    return std::abs(one.x - other.x) + std::abs(one.y - other.y) + std::abs(one.z - other.z);
}

std::string placeOf(GridPosition3 cell)
{
    return std::to_string(cell.x) + "," + std::to_string(cell.y) + (cell.z == 1 ? "" : "," + std::to_string(cell.z));
}

// What a move did to the board, for whoever reads a solution.
std::vector<std::string> eventsBetween(const Puzzle& puzzle, const GameState& before, const GameState& after)
{
    std::vector<std::string> events;
    const auto compare = [&](const std::string& name, const auto& old, const auto& now) {
        if (now.dead && !old.dead) events.push_back(name + " " + placeOf(old.cell) + " is gone");
        else if (now.fallen && !old.fallen) events.push_back(name + " " + placeOf(old.cell) + " sinks at " + placeOf(now.cell));
        else if (now.cell != old.cell) events.push_back(name + " " + placeOf(old.cell) + " to " + placeOf(now.cell));
    };
    for (std::size_t index = 0; index < std::min(before.movables.size(), after.movables.size()); ++index) {
        const auto& old = before.movables[index];
        const auto& now = after.movables[index];
        const std::string name = boardSketch::nameOf(old.type);
        compare(name, old, now);
        if (!now.dead && now.quarterTurns != old.quarterTurns && hasDirection(now.type)) events.push_back(name + " turns");
        if (old.dead && !now.dead) events.push_back(name + " is put down at " + placeOf(now.cell));
    }
    for (std::size_t index = before.movables.size(); index < after.movables.size(); ++index)
        events.push_back(boardSketch::nameOf(after.movables[index].type) + " appears at " + placeOf(after.movables[index].cell));
    for (std::size_t index = 0; index < std::min(before.enemies.size(), after.enemies.size()); ++index)
        compare("enemy", before.enemies[index], after.enemies[index]);
    if (after.players.size() != before.players.size())
        events.push_back("there are now " + std::to_string(after.players.size()) + " heroes");
    const auto moved = [&](const std::string& name, const auto& old, const auto& now) {
        for (std::size_t index = 0; index < std::min(old.size(), now.size()); ++index) {
            if (old[index].cell != now[index].cell)
                events.push_back(name + " " + placeOf(old[index].cell) + " to " + placeOf(now[index].cell));
        }
    };
    moved("elevator", before.elevators, after.elevators);
    moved("minecart", before.minecarts, after.minecarts);
    const auto added = [&](const auto& old, const auto& now, const std::string& name, const std::string& what) {
        for (const GridPosition3 cell : now) {
            if (!contains(old, cell)) events.push_back(name + " " + placeOf(cell) + " " + what);
        }
    };
    added(before.crumbledFloors, after.crumbledFloors, "floor", "breaks");
    added(before.activeLevers, after.activeLevers, "lever", "is on");
    added(after.activeLevers, before.activeLevers, "lever", "is off");
    added(before.unlockedGates, after.unlockedGates, "gate", "is unlocked");
    added(before.collectedPowerups, after.collectedPowerups, "powerup", "is taken");
    for (const auto& gate : puzzle.gates()) {
        const bool open = rules::isGateOpen(puzzle, after, gate);
        if (open != rules::isGateOpen(puzzle, before, gate))
            events.push_back("gate " + placeOf(gate.cell) + (open ? " opens" : " closes"));
    }
    return events;
}

// Whether a step shoved another hero, or left copies of this one in other places
// beside each other.
bool movesHeroesApart(const GameState& before, const GameState& after, EntityId mover)
{
    if (before.players.size() != after.players.size()) return true;
    std::optional<GridPosition3> step;
    for (std::size_t hero = 0; hero < before.players.size(); ++hero) {
        const GridPosition3 from = before.players[hero].cell;
        const GridPosition3 to = after.players[hero].cell;
        const GridPosition3 moved { to.x - from.x, to.y - from.y, to.z - from.z };
        if (rules::playerControllerId(before, hero) != mover) {
            if (from != to) return true;
        } else if (step.value_or(moved) != moved) {
            return true;
        } else {
            step = moved;
        }
    }
    return false;
}

// Which things moved just as the hero did, as a number that is the same as long as
// they stay in the same places beside the hero. Zero if anything else happened.
std::uint32_t takenAlong(const GameState& before, const GameState& after, BoardMove move)
{
    if (before.players.size() != after.players.size() || before.movables.size() != after.movables.size() ||
        before.enemies.size() != after.enemies.size() || before.minecarts != after.minecarts || before.elevators != after.elevators ||
        before.crumbledFloors != after.crumbledFloors || before.activeLevers != after.activeLevers ||
        before.unlockedGates != after.unlockedGates || before.collectedPowerups != after.collectedPowerups)
        return 0;
    std::size_t hero = 0;
    while (hero < before.players.size() && rules::playerControllerId(before, hero) != move.hero) ++hero;
    if (hero == before.players.size()) return 0;
    const GridPosition3 from = before.players[hero].cell;
    const GridPosition3 to = after.players[hero].cell;
    std::uint32_t taken = 0;
    bool only = true;
    const auto compare = [&](std::uint32_t kind, const auto& old, const auto& now) {
        for (std::size_t index = 0; index < old.size(); ++index) {
            if (old[index] == now[index]) continue;
            auto moved = old[index];
            moved.cell = { from.x + (now[index].cell.x - to.x), from.y + (now[index].cell.y - to.y), from.z + (now[index].cell.z - to.z) };
            only = only && moved.cell == old[index].cell && now[index].dead == old[index].dead && now[index].fallen == old[index].fallen &&
                now[index].quarterTurns == old[index].quarterTurns;
            // The order does not matter, as two equal things may have changed places.
            const auto place = static_cast<std::uint32_t>((now[index].cell.x - to.x + 512) * 1024 + (now[index].cell.y - to.y + 512));
            taken += (place + 1) * 2654435761u ^ (kind * 97u + static_cast<std::uint32_t>(now[index].cell.z - to.z)) * 40503u;
        }
    };
    compare(1, before.movables, after.movables);
    compare(2, before.enemies, after.enemies);
    for (std::size_t other = 0; other < before.players.size(); ++other) {
        if (other != hero && before.players[other].cell != after.players[other].cell) only = false;
    }
    return only ? taken : 0;
}

// The positions found so far, by number, and how to find more.
class Positions {
public:
    static constexpr std::uint32_t none = PackedLists::none;

    // Which moves to write down.
    enum class Record : std::uint8_t {
        // Only the first to each position.
        None,
        // And those that change the board. The others join positions into boards.
        Changes,
        // All of them, and how they are made.
        Moves,
    };

    Positions(const Puzzle& puzzle, const BoardMover& mover, TaskSystem* tasks, Record record)
        : puzzle_(puzzle), mover_(mover), tasks_(tasks), record_(record)
    {
    }

    [[nodiscard]] std::size_t size() const { return parents_.size(); }
    [[nodiscard]] bool solved(std::uint32_t position) const { return solved_[position]; }
    [[nodiscard]] bool restless() const { return restless_; }

    // Adds a position that nothing led to. Returns its number.
    std::uint32_t add(GameState state)
    {
        Fresh fresh;
        describe(state, fresh);
        const auto [layout, heroes] = number(fresh);
        const std::uint32_t known = find(layout, heroes);
        return known != none ? known : addPosition(layout, heroes, std::nullopt, rules::isAtUnlockedEnd(puzzle_, state));
    }

    // Makes every move from the positions first, first + 1, ... last - 1.
    void look(std::uint32_t first, std::uint32_t last)
    {
        lookAt(last - first, [&](std::size_t index) { return first + static_cast<std::uint32_t>(index); });
        edgeEnds_.resize(record_ == Record::None ? 0 : last, static_cast<std::uint32_t>(edges_.size()));
    }
    // Makes every move from these positions.
    void look(std::span<const std::uint32_t> positions)
    {
        lookAt(positions.size(), [&](std::size_t index) { return positions[index]; });
    }

    // The first of the positions that look the same and that walking joins.
    [[nodiscard]] std::uint32_t boardOf(std::uint32_t position)
    {
        for (;;) {
            const std::uint32_t next = board(position).load(std::memory_order_relaxed);
            if (next == position) return position;
            const std::uint32_t after = board(next).load(std::memory_order_relaxed);
            board(position).store(after, std::memory_order_relaxed);
            position = after;
        }
    }
    // Where the recorded moves lead. Only of positions looked at in order.
    [[nodiscard]] std::span<const std::uint32_t> edgesFrom(std::uint32_t position) const
    {
        return partFrom(edges_, position);
    }
    // How each of them is made, if all moves are recorded.
    struct Step {
        // The place of its key in `stepKeys`.
        std::uint8_t key = 0;
        // The heroes are numbered as they come.
        std::uint8_t hero = 0;
        // Whether anything but the hero is not as it was.
        bool changes = false;
        // Which things came along, and where they are beside the hero. Zero if anything
        // else happened, or nothing.
        std::uint32_t taken = 0;

        // Whether a player would call both of them one action. That is so for a push in
        // one direction, and for taking the same things along in any direction.
        [[nodiscard]] bool goesOnWith(const Step& next) const
        {
            return changes && next.changes && hero == next.hero && ((key == next.key && key < 4) || (taken != 0 && taken == next.taken));
        }
    };
    static constexpr std::string_view stepKeys = "UDLRAG";
    [[nodiscard]] std::span<const Step> stepsFrom(std::uint32_t position) const { return partFrom(steps_, position); }
    [[nodiscard]] std::size_t heroCount() const { return controllers_.size(); }
    // The first move between two positions.
    [[nodiscard]] BoardMove moveBetween(std::uint32_t from, std::uint32_t to) const
    {
        Part part;
        part.state = stateOf(from);
        part.layout = layouts_[from];
        for (const BoardMove move : mover_.moves(part.state)) {
            Found found { .from = from };
            if (follow(part, move, found) && found.to == to) return move;
        }
        throw std::logic_error("no move leads from a position to the next");
    }
    // The way to a position by which it was found, from one that was added.
    [[nodiscard]] std::vector<std::uint32_t> wayTo(std::uint32_t position) const
    {
        std::vector<std::uint32_t> way { position };
        for (; parents_[position] != position; way.push_back(position)) position = parents_[position];
        std::ranges::reverse(way);
        return way;
    }

    [[nodiscard]] GameState stateOf(std::uint32_t position) const
    {
        GameState state;
        packer_.unpackLayout(allLayouts_[layouts_[position]], state);
        packer_.unpackHeroes(allHeroes_[heroes_[position]], state.players);
        return state;
    }

    // How the board looks without the heroes, which is what a player would say is
    // the same board.
    [[nodiscard]] std::uint32_t lookOf(std::uint32_t position) const { return looks_[layouts_[position]]; }
    // Where everything is, as numbers that are the same for what plays the same.
    // The first number stands for all that is not a unit, then come the things.
    using Units = std::vector<std::uint64_t>;
    void unitsOf(std::uint32_t position, Units& units) const
    {
        const auto words = allLooks_[lookOf(position)];
        units.assign(1, ~(std::uint64_t { words[0] } | std::uint64_t { words[1] } << 16));
        addUnits(words.subspan(2), units);
    }
    void heroesOf(std::uint32_t position, Units& units) const
    {
        units.clear();
        addUnits(allPlayedHeroes_[playedHeroes_[heroes_[position]]], units);
    }

private:
    static constexpr std::size_t partSize = 128;

    // The words of a state that has something in it that was not seen before, or
    // the state if they are not enough.
    struct Fresh {
        StatePacker::Words layout;
        StatePacker::Words heroes;
        StatePacker::Words playedLayout;
        StatePacker::Words playedHeroes;
        StatePacker::Words look;
        std::optional<GameState> state;
    };

    // What a move led to: a position, or what a new one is made of.
    struct Found {
        std::uint32_t from = 0;
        std::uint32_t to = none;
        std::uint32_t layout = none;
        std::uint32_t heroes = none;
        std::uint32_t fresh = none;
        bool solved = false;
        // Whether it did something that only shows in where the heroes are.
        bool shoves = false;
        std::uint32_t taken = 0;
        BoardMove move;
    };

    // What one worker does at a time, and the storage it uses again.
    struct Part {
        std::vector<Found> found;
        std::vector<Fresh> fresh;
        std::size_t freshCount = 0;
        GameState state;
        std::uint32_t layout = none;
        StatePacker::Words layoutWords;
        StatePacker::Words heroWords;
    };

    template <class PositionAt>
    void lookAt(std::size_t total, const PositionAt& positionAt)
    {
        const std::size_t count = (total + partSize - 1) / partSize;
        if (parts_.size() < count) parts_.resize(count);
        const auto lookAtParts = [&](std::size_t begin, std::size_t end) {
            for (std::size_t part = begin; part < end; ++part) {
                parts_[part].found.clear();
                parts_[part].freshCount = 0;
                for (std::size_t index = part * partSize; index < std::min(total, (part + 1) * partSize); ++index)
                    lookFrom(positionAt(index), parts_[part]);
            }
        };
        if (tasks_) tasks_->parallelFor(count, 1, lookAtParts);
        else lookAtParts(0, count);
        // Numbered one after the other, so that the answer is always the same.
        for (std::size_t part = 0; part < count; ++part) {
            for (const Found& found : parts_[part].found) accept(found, parts_[part]);
        }
    }

    void accept(const Found& found, Part& part)
    {
        std::uint32_t to = found.to;
        if (to == none) {
            const auto [layout, heroes] = found.fresh == none
                ? std::pair(found.layout, found.heroes) : number(part.fresh[found.fresh]);
            to = find(layout, heroes);
            if (to == none) to = addPosition(layout, heroes, found.from, found.solved);
        }
        if (record_ == Record::None) return;
        const bool changes = !sameLook(found.from, to);
        if (record_ == Record::Changes && !changes) {
            join(found.from, to);
            return;
        }
        edgeEnds_.resize(found.from, static_cast<std::uint32_t>(edges_.size()));
        edges_.push_back(to);
        if (record_ == Record::Moves) {
            if (!changes && !found.shoves) join(found.from, to);
            steps_.push_back({ .key = static_cast<std::uint8_t>(stepKeys.find(found.move.key)),
                .hero = numberOf(found.move.hero), .changes = changes || found.shoves, .taken = found.taken });
        }
        if (edges_.size() >= none) throw std::runtime_error("the board has too many positions");
    }

    // Only reads what is known, as others do so too, and joins positions.
    void lookFrom(std::uint32_t from, Part& part)
    {
        if (solved_[from]) return;
        if (part.layout != layouts_[from]) packer_.unpackLayout(allLayouts_[layouts_[from]], part.state);
        part.layout = layouts_[from];
        packer_.unpackHeroes(allHeroes_[heroes_[from]], part.state.players);
        for (const BoardMove move : mover_.moves(part.state)) {
            Found found { .from = from, .move = move };
            if (!follow(part, move, found) || found.to == from || (found.to != none && record_ == Record::None)) continue;
            if (found.to != none && record_ == Record::Changes && sameLook(from, found.to)) join(from, found.to);
            else part.found.push_back(found);
        }
    }

    // Makes a move from the part's state, which is that of `found.from`. Returns
    // false if it leads to no position.
    bool follow(Part& part, BoardMove move, Found& found) const
    {
        if (stepPlainly(part, move, found)) return true;
        auto state = mover_.after(part.state, move);
        if (!state) restless_ = true;
        // The others may play on, but nobody finishes a level with a dead hero.
        if (!state || *state == part.state || rules::anyPlayerDead(*state)) return false;
        if (record_ == Record::Moves) {
            found.shoves = !directionOf(move) || movesHeroesApart(part.state, *state, move.hero);
            if (!found.shoves) found.taken = takenAlong(part.state, *state, move);
        }
        identify(*state, part, found);
        return true;
    }

    void identify(GameState& state, Part& part, Found& found) const
    {
        if (packer_.packLayout(state, part.layoutWords) && packer_.packHeroes(state.players, part.heroWords)) {
            found.layout = allLayouts_.find(part.layoutWords);
            found.heroes = allHeroes_.find(part.heroWords);
        }
        if (found.layout != none && found.heroes != none) {
            found.to = find(found.layout, found.heroes);
        } else {
            found.fresh = static_cast<std::uint32_t>(part.freshCount++);
            if (part.fresh.size() < part.freshCount) part.fresh.emplace_back();
            describe(state, part.fresh[found.fresh]);
        }
        if (found.to == none) found.solved = rules::isAtUnlockedEnd(puzzle_, state);
    }

    // Most moves only bring a hero to the next cell. Returns whether this one
    // does, and where to if the heroes are known like this already.
    bool stepPlainly(Part& part, BoardMove move, Found& found) const
    {
        const auto direction = directionOf(move);
        if (!direction) return false;
        auto& heroes = part.state.players;
        for (std::size_t index = 0; index < heroes.size(); ++index) {
            if (heroes[index].dead || rules::playerControllerId(part.state, index) != move.hero) continue;
            const auto to = mover_.plainStep(part.state, index, *direction);
            if (!to) return false;
            if (*to == heroes[index].cell) {
                found.to = found.from;
                return true;
            }
            const GridPosition3 cell = std::exchange(heroes[index].cell, *to);
            const auto facing = heroes[index].facing;
            if (mover_.headingsMatter()) heroes[index].facing = direction;
            if (packer_.packHeroes(heroes, part.heroWords)) found.heroes = allHeroes_.find(part.heroWords);
            heroes[index].cell = cell;
            heroes[index].facing = facing;
            if (found.heroes == none) return false;
            found.layout = part.layout;
            found.to = find(found.layout, found.heroes);
            return true;
        }
        return false;
    }

    void describe(GameState& state, Fresh& fresh) const
    {
        fresh.state.reset();
        GameState played = mover_.played(state);
        bool known = packer_.packLayout(state, fresh.layout) && packer_.packHeroes(state.players, fresh.heroes) &&
            playedPacker_.packLayout(played, fresh.playedLayout) && playedPacker_.packHeroes(played.players, fresh.playedHeroes);
        withoutPistons(played);
        known = known && playedPacker_.packLayout(played, fresh.look);
        if (!known) fresh.state = state;
    }

    // A piston is out or in with what stands on a plate, so a hero who passes one
    // does not make another board.
    static void withoutPistons(GameState& played)
    {
        for (auto& piston : played.pistons) piston.extended = false;
    }

    // The numbers of a layout and of heroes that may be new.
    std::pair<std::uint32_t, std::uint32_t> number(Fresh& fresh)
    {
        if (fresh.state) {
            GameState state = std::move(*fresh.state);
            packer_.learn(state);
            GameState played = mover_.played(state);
            playedPacker_.learn(played);
            withoutPistons(played);
            playedPacker_.learn(played);
            describe(state, fresh);
        }
        const std::uint32_t layout = allLayouts_.add(fresh.layout);
        if (layout == playedLayouts_.size()) {
            playedLayouts_.push_back(allPlayedLayouts_.add(fresh.playedLayout));
            looks_.push_back(allLooks_.add(fresh.look));
        }
        const std::uint32_t heroes = allHeroes_.add(fresh.heroes);
        if (heroes == playedHeroes_.size()) playedHeroes_.push_back(allPlayedHeroes_.add(fresh.playedHeroes));
        return { layout, heroes };
    }

    // The position that plays the same, if there is one.
    [[nodiscard]] std::uint32_t find(std::uint32_t layout, std::uint32_t heroes) const
    {
        return index_.find(playedLayouts_[layout], playedHeroes_[heroes]);
    }

    std::uint32_t addPosition(std::uint32_t layout, std::uint32_t heroes, std::optional<std::uint32_t> parent, bool solved)
    {
        const auto position = static_cast<std::uint32_t>(size());
        index_.add(playedLayouts_[layout], playedHeroes_[heroes], position);
        layouts_.push_back(layout);
        heroes_.push_back(heroes);
        parents_.push_back(parent.value_or(position));
        solved_.push_back(solved);
        if (record_ != Record::None) boards_.push_back(position);
        return position;
    }

    [[nodiscard]] bool sameLook(std::uint32_t one, std::uint32_t other) const
    {
        return lookOf(one) == lookOf(other);
    }

    // Every position points to itself or to an earlier one of its board. Two workers
    // can join at the same time: whoever comes second tries again.
    void join(std::uint32_t one, std::uint32_t other)
    {
        for (;;) {
            one = boardOf(one);
            other = boardOf(other);
            if (one == other) return;
            if (one < other) std::swap(one, other);
            if (std::uint32_t expected = one; board(one).compare_exchange_strong(expected, other, std::memory_order_relaxed)) return;
        }
    }
    [[nodiscard]] std::atomic_ref<std::uint32_t> board(std::uint32_t position) { return std::atomic_ref(boards_[position]); }

    template <class T>
    [[nodiscard]] std::span<const T> partFrom(const std::vector<T>& all, std::uint32_t position) const
    {
        if (position >= edgeEnds_.size()) return {};
        const std::size_t begin = position == 0 ? 0 : edgeEnds_[position - 1];
        return std::span(all).subspan(begin, edgeEnds_[position] - begin);
    }

    std::uint8_t numberOf(EntityId controller)
    {
        const auto known = std::ranges::find(controllers_, controller);
        const auto number = static_cast<std::uint8_t>(known - controllers_.begin());
        if (known == controllers_.end()) controllers_.push_back(controller);
        return number;
    }

    static void addUnits(std::span<const PackedLists::Word> words, Units& units)
    {
        for (; !words.empty(); words = words.subspan(4)) {
            units.push_back(std::uint64_t { words[0] } << 48 | std::uint64_t { words[1] } << 32 |
                std::uint64_t { words[2] } << 16 | words[3]);
        }
    }

    const Puzzle& puzzle_;
    const BoardMover& mover_;
    TaskSystem* tasks_;
    Record record_;
    mutable std::atomic<bool> restless_ = false;

    // Everything that states are made of, as it is and as `played` has it.
    StatePacker packer_;
    StatePacker playedPacker_;
    PackedLists allLayouts_;
    PackedLists allHeroes_;
    PackedLists allPlayedLayouts_;
    PackedLists allPlayedHeroes_;
    PackedLists allLooks_;
    // Of each layout, and of all the heroes together.
    std::vector<std::uint32_t> playedLayouts_;
    std::vector<std::uint32_t> looks_;
    std::vector<std::uint32_t> playedHeroes_;

    // Of each position.
    PositionIndex index_;
    std::vector<std::uint32_t> layouts_;
    std::vector<std::uint32_t> heroes_;
    std::vector<std::uint32_t> parents_;
    std::vector<bool> solved_;
    std::vector<std::uint32_t> boards_;
    std::vector<std::uint32_t> edgeEnds_;
    std::vector<std::uint32_t> edges_;
    std::vector<Step> steps_;
    std::vector<EntityId> controllers_;

    std::vector<Part> parts_;
};

// The graph of the boards, which is that of the positions with every walk taken
// out: what is left is what a player has to think about.
struct Boards {
    static constexpr int never = -1;

    // Where the changes of each board lead, one list after the other.
    struct Edges {
        std::vector<std::size_t> ends;
        std::vector<std::uint32_t> to;

        // From pairs of boards, in any order and with repeats.
        Edges(std::vector<std::uint64_t> pairs, std::size_t boards)
        {
            std::ranges::sort(pairs);
            const auto repeated = std::ranges::unique(pairs);
            pairs.erase(repeated.begin(), repeated.end());
            ends.reserve(boards);
            to.reserve(pairs.size());
            for (const std::uint64_t pair : pairs) {
                ends.resize(static_cast<std::size_t>(pair >> 32), to.size());
                to.push_back(static_cast<std::uint32_t>(pair));
            }
            ends.resize(boards, to.size());
        }

        [[nodiscard]] std::span<const std::uint32_t> operator[](std::size_t board) const
        {
            const std::size_t begin = board == 0 ? 0 : ends[board - 1];
            return std::span(to).subspan(begin, ends[board] - begin);
        }
    };

    std::vector<std::uint32_t> of; // of each position
    std::vector<char> solved;
    std::optional<Edges> next;

    explicit Boards(Positions& positions)
    {
        // The first position of a board comes before all others.
        of.resize(positions.size());
        for (std::uint32_t position = 0; position < positions.size(); ++position) {
            const std::uint32_t first = positions.boardOf(position);
            if (first == position) {
                of[position] = static_cast<std::uint32_t>(solved.size());
                solved.push_back(0);
            } else {
                of[position] = of[first];
            }
            if (positions.solved(position)) solved[of[position]] = 1;
        }
        std::vector<std::uint64_t> pairs;
        for (std::uint32_t from = 0; from < positions.size(); ++from) {
            for (const std::uint32_t to : positions.edgesFrom(from)) {
                if (of[from] != of[to]) pairs.push_back(std::uint64_t { of[from] } << 32 | of[to]);
            }
        }
        next.emplace(std::move(pairs), solved.size());
    }

    // The fewest changes from the first board to a solved one.
    [[nodiscard]] int changesToSolve() const
    {
        const auto distance = distances({ of[0] }, *next);
        int fewest = never;
        for (std::size_t board = 0; board < solved.size(); ++board) {
            if (solved[board] && distance[board] != never && (fewest == never || distance[board] < fewest))
                fewest = distance[board];
        }
        return fewest;
    }

    // Whether each board can still be solved.
    [[nodiscard]] std::vector<char> alive() const
    {
        std::vector<std::uint64_t> pairs;
        std::vector<std::uint32_t> ends;
        for (std::uint32_t board = 0; board < solved.size(); ++board) {
            if (solved[board]) ends.push_back(board);
            for (const std::uint32_t to : (*next)[board]) pairs.push_back(std::uint64_t { to } << 32 | board);
        }
        std::vector<char> result;
        for (const int distance : distances(std::move(ends), Edges(std::move(pairs), solved.size()))) result.push_back(distance != never);
        return result;
    }

    // How likely a player gets there who makes any of the possible changes each
    // time, gives up in a dead end and has six times the changes it needs.
    [[nodiscard]] double chance(int changes, const std::vector<char>& alive) const
    {
        const int tries = std::min(400, 6 * std::max(1, changes));
        std::vector<double> now(solved.size());
        now[of[0]] = 1.0;
        double solvedChance = 0.0;
        for (int change = 0; change < tries; ++change) {
            std::vector<double> then(solved.size());
            for (std::size_t board = 0; board < solved.size(); ++board) {
                const auto options = (*next)[board];
                if (now[board] <= 0.0 || !alive[board] || options.empty()) continue;
                const double each = now[board] / static_cast<double>(options.size());
                for (const std::uint32_t to : options) (solved[to] ? solvedChance : then[to]) += each;
            }
            now.swap(then);
        }
        return solvedChance;
    }

private:
    static std::vector<int> distances(std::vector<std::uint32_t> queue, const Edges& edges)
    {
        std::vector<int> result(edges.ends.size(), never);
        for (const std::uint32_t start : queue) result[start] = 0;
        for (std::size_t at = 0; at < queue.size(); ++at) {
            const std::uint32_t from = queue[at];
            for (const std::uint32_t to : edges[from]) {
                if (result[to] != never) continue;
                result[to] = result[from] + 1;
                queue.push_back(to);
            }
        }
        return result;
    }
};

// Looks at every position, until there are too many. Returns whether that was
// all. It goes by the number of moves, so the first solved position is one that
// takes the fewest.
bool lookAtAll(Positions& positions, std::size_t limit)
{
    // Enough to keep the workers busy, and few enough not to fill the memory.
    constexpr std::size_t roundSize = 16'384;
    for (std::size_t next = 0; next < positions.size();) {
        if (positions.size() > limit) return false;
        const std::size_t last = std::min(positions.size(), next + roundSize);
        positions.look(static_cast<std::uint32_t>(next), static_cast<std::uint32_t>(last));
        next = last;
    }
    return true;
}

// Positions to look at. First come those where something is where it was not
// before, and of them those with the least left to do.
class Frontier {
public:
    // Units are where they were before if they were in a position of this group.
    void add(std::uint32_t position, std::span<const std::uint64_t> units, std::size_t left, std::size_t group)
    {
        constexpr std::size_t most = 0xffff;
        next_.push(novelty(units, group) << 48 | std::uint64_t { std::min(left, most) } << 32 | position);
    }

    // Moves the next ones to `round`, without those in `looked`, and adds them there.
    void take(std::size_t count, std::vector<std::uint32_t>& round, std::vector<bool>& looked)
    {
        for (; count > 0 && !next_.empty(); next_.pop()) {
            const auto position = static_cast<std::uint32_t>(next_.top());
            if (looked[position]) continue;
            looked[position] = true;
            round.push_back(position);
            --count;
        }
    }

private:
    // 0 if a unit is where none like it was, 1 if two are where they were not at
    // the same time, and 2 if not even that.
    std::uint64_t novelty(std::span<const std::uint64_t> units, std::size_t group)
    {
        if (groups_.size() <= group) groups_.resize(group + 1);
        Pairs& pairs = groups_[group];
        numbers_.clear();
        for (const std::uint64_t unit : units) {
            const auto next = static_cast<std::uint32_t>(known_.size());
            numbers_.push_back(known_.try_emplace(unit, next).first->second);
        }
        std::uint64_t result = 2;
        for (std::size_t one = 0; one < numbers_.size(); ++one) {
            for (std::size_t other = 0; other <= one; ++other) {
                const auto [low, high] = std::minmax(numbers_[one], numbers_[other]);
                if (pairs.size() <= high) pairs.resize(std::size_t { high } + 1);
                if (pairs[high].empty()) pairs[high].resize(std::size_t { high } + 1);
                if (pairs[high][low]) continue;
                pairs[high][low] = true;
                result = std::min<std::uint64_t>(result, one == other ? 0 : 1);
            }
        }
        return result;
    }

    using Pairs = std::vector<std::vector<bool>>;

    std::priority_queue<std::uint64_t, std::vector<std::uint64_t>, std::greater<>> next_;
    std::unordered_map<std::uint64_t, std::uint32_t> known_;
    std::vector<Pairs> groups_;
    std::vector<std::uint32_t> numbers_;
};

// How much is left to do, as far as that can be counted.
std::size_t leftToDo(const Puzzle& puzzle, const GameState& state)
{
    const auto missing = [](const auto& list, const auto& done) {
        return static_cast<std::size_t>(std::ranges::count_if(list, [&](const auto& one) { return !done(one); }));
    };
    return missing(state.players, [&](const auto& hero) { return puzzle.isEnd(hero.cell); }) +
        missing(puzzle.pressurePlates(), [&](GridPosition3 plate) { return rules::isPressurePlateActive(puzzle, state, plate); });
}

// Looks for any solution of a board that has too many positions to look at all.
// Returns the way to a solved position.
std::vector<std::uint32_t> lookForSolution(const Puzzle& puzzle, Positions& positions, std::size_t limit)
{
    // More at once is faster, but looks at more that does not matter.
    constexpr std::size_t roundSize = 256;
    // To the first, what was somewhere before is new again once there is less left
    // to do. Some boards need the one and some the other, so they take turns.
    Frontier byProgress;
    Frontier overall;
    Positions::Units units;
    Positions::Units heroes;
    std::vector<std::uint32_t> round;
    std::vector<bool> looked;
    for (std::uint32_t seen = 0; positions.size() <= limit;) {
        for (; seen < positions.size(); ++seen) {
            if (positions.solved(seen)) return positions.wayTo(seen);
            const std::size_t left = leftToDo(puzzle, positions.stateOf(seen));
            positions.unitsOf(seen, units);
            positions.heroesOf(seen, heroes);
            units.insert(units.end(), heroes.begin(), heroes.end());
            byProgress.add(seen, units, left, left);
            overall.add(seen, units, left, 0);
        }
        looked.resize(positions.size());
        round.clear();
        byProgress.take(roundSize / 2, round, looked);
        overall.take(roundSize / 2, round, looked);
        if (round.empty()) break;
        positions.look(round);
    }
    return {};
}

// The shortest way from the first position to a solved one by recorded moves.
std::vector<std::uint32_t> shortestWay(const Positions& positions)
{
    std::vector<std::uint32_t> parents(positions.size(), Positions::none);
    std::vector<std::uint32_t> queue { 0 };
    parents[0] = 0;
    for (std::size_t at = 0; at < queue.size(); ++at) {
        std::uint32_t position = queue[at];
        if (positions.solved(position)) {
            std::vector<std::uint32_t> way { position };
            for (; position != 0; way.push_back(position)) position = parents[position];
            std::ranges::reverse(way);
            return way;
        }
        for (const std::uint32_t to : positions.edgesFrom(position)) {
            if (parents[to] != Positions::none) continue;
            parents[to] = position;
            queue.push_back(to);
        }
    }
    return {};
}

// Presses C until the hero of this move is the one that moves. Returns the keys.
std::string chooseHero(GameplaySession& session, BoardMove move)
{
    std::string keys;
    for (std::size_t tries = 0; move.key != 'A' && session.activeHeroController() != move.hero; ++tries) {
        if (tries > session.state().players.size()) throw std::runtime_error("the solution needs a hero nobody can choose");
        session.cycleActiveHero();
        keys += 'C';
    }
    return keys;
}

// Plays the solution in one go, as a player would, to know when to press C.
void describeSolution(
    const Puzzle& puzzle, const Positions& positions, const std::vector<std::uint32_t>& way, const Boards* boards, BoardReport& report)
{
    GameplaySession session;
    session.reset(puzzle);
    (void)BoardMover::playUntilRest(puzzle, session, ' ');
    BoardChange step;
    for (std::size_t index = 1; index < way.size(); ++index) {
        const BoardMove move = positions.moveBetween(way[index - 1], way[index]);
        const std::string keys = chooseHero(session, move) + move.key;
        const GameState before = session.state();
        (void)BoardMover::playUntilRest(puzzle, session, move.key);
        step.keys += keys;
        report.keys += keys;
        auto events = eventsBetween(puzzle, before, session.state());
        const bool changed = boards
            ? boards->of[way[index - 1]] != boards->of[way[index]] : !events.empty();
        for (std::size_t hero = 0; hero < std::min(before.players.size(), session.state().players.size()); ++hero) {
            const CharacterType old = before.players[hero].character.value_or(puzzle.character());
            const CharacterType now = session.state().players[hero].character.value_or(puzzle.character());
            if (now != old)
                events.push_back(boardSketch::nameOf(startTileForCharacter(old)) + " becomes " +
                    boardSketch::nameOf(startTileForCharacter(now)));
        }
        std::ranges::move(events, std::back_inserter(step.events));
        if (changed || index + 1 == way.size()) report.steps.push_back(std::exchange(step, {}));
    }
    report.moves = static_cast<int>(way.size()) - 1;
}

// The way with the fewest actions from the first position to a solved one, and
// of those the one with the fewest moves. Where each action begins is in `begins`.
struct ActionWay {
    std::vector<std::uint32_t> positions;
    std::vector<std::size_t> begins;
};

ActionWay wayWithFewestActions(const Positions& positions)
{
    // What someone is doing at a position: nothing yet, or for each hero to walk, or
    // what changed something with one of the keys.
    using Step = Positions::Step;
    constexpr std::uint32_t walks = 0;
    constexpr auto perHero = static_cast<std::uint32_t>(1 + Positions::stepKeys.size());
    const auto kinds = static_cast<std::uint32_t>(positions.heroCount() * perHero + 1);
    const std::uint32_t nothingYet = kinds - 1;
    struct Arrival {
        std::uint32_t actions = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t moves = 0;
        std::uint64_t from = 0;
        Step last {};

        [[nodiscard]] auto cost() const { return std::pair(actions, moves); }
    };
    // A position and what someone is doing there.
    using Moment = std::uint64_t;
    std::unordered_map<Moment, Arrival> arrivals;
    using Next = std::tuple<std::uint32_t, std::uint32_t, Moment>;
    std::priority_queue<Next, std::vector<Next>, std::greater<>> queue;
    arrivals[nothingYet] = { .actions = 0, .moves = 0, .from = nothingYet };
    queue.emplace(0, 0, nothingYet);
    while (!queue.empty()) {
        const auto [actions, moves, moment] = queue.top();
        queue.pop();
        const Arrival here = arrivals.at(moment);
        if (here.cost() != std::pair(actions, moves)) continue;
        const auto position = static_cast<std::uint32_t>(moment / kinds);
        const auto kind = static_cast<std::uint32_t>(moment % kinds);
        if (positions.solved(position)) {
            ActionWay way;
            for (Moment at = moment;; at = arrivals.at(at).from) {
                const Arrival& arrival = arrivals.at(at);
                way.positions.push_back(static_cast<std::uint32_t>(at / kinds));
                if (arrival.from == at) break;
                if (arrivals.at(arrival.from).actions != arrival.actions) way.begins.push_back(arrival.moves - 1);
            }
            std::ranges::reverse(way.positions);
            std::ranges::reverse(way.begins);
            return way;
        }
        const auto edges = positions.edgesFrom(position);
        const auto steps = positions.stepsFrom(position);
        for (std::size_t index = 0; index < edges.size(); ++index) {
            Step step = steps[index];
            // Whoever walked to a lever is the one who pulls it.
            const bool activates = Positions::stepKeys[step.key] == 'A';
            if (activates && kind != nothingYet) step.hero = static_cast<std::uint8_t>(kind / perHero);
            // The walk to a change is part of it.
            const bool walked = kind != nothingYet && kind == step.hero * perHero + walks;
            const bool goesOn = walked || (kind != nothingYet && here.last.goesOnWith(step));
            const Arrival arrival { .actions = actions + (goesOn ? 0 : 1), .moves = moves + 1, .from = moment, .last = step };
            const Moment next = Moment { edges[index] } * kinds + step.hero * perHero + (step.changes ? 1 + step.key : walks);
            const auto [known, fresh] = arrivals.try_emplace(next, arrival);
            if (!fresh) {
                if (known->second.cost() <= arrival.cost()) continue;
                known->second = arrival;
            }
            queue.emplace(arrival.actions, arrival.moves, next);
        }
    }
    return {};
}

// The boards and the actions between them. Where the heroes walk is left out.
BoardChoices choicesOf(Positions& positions)
{
    BoardChoices choices;
    std::vector<std::uint32_t> boards(positions.size());
    std::vector<std::uint32_t> queue;
    for (std::uint32_t position = 0; position < positions.size(); ++position) {
        const std::uint32_t first = positions.boardOf(position);
        if (first == position) {
            boards[position] = static_cast<std::uint32_t>(choices.left.size());
            choices.left.push_back(BoardChoices::never);
        } else {
            boards[position] = boards[first];
        }
        if (positions.solved(position) && choices.left[boards[position]] == BoardChoices::never) {
            choices.left[boards[position]] = 0;
            queue.push_back(boards[position]);
        }
    }
    choices.start = boards[0];

    std::vector<std::uint64_t> pairs;
    std::vector<std::uint64_t> backwards;
    std::vector<std::uint32_t> reached;
    const auto lead = [&](std::uint32_t from, std::uint32_t to) {
        if (boards[from] != boards[to]) pairs.push_back(std::uint64_t { boards[from] } << 32 | boards[to]);
    };
    for (std::uint32_t from = 0; from < positions.size(); ++from) {
        const auto edges = positions.edgesFrom(from);
        const auto steps = positions.stepsFrom(from);
        for (std::size_t index = 0; index < edges.size(); ++index) {
            // An action can end after each step. The room for things that are taken along
            // is not large, and a push on a ring of belts could go on for ever.
            constexpr std::size_t most = 64;
            reached.assign(1, edges[index]);
            if (boards[from] == boards[edges[index]]) continue;
            for (std::size_t at = 0; at < reached.size(); ++at) {
                lead(from, reached[at]);
                const auto further = positions.stepsFrom(reached[at]);
                for (std::size_t next = 0; next < further.size() && reached.size() < most; ++next) {
                    const std::uint32_t to = positions.edgesFrom(reached[at])[next];
                    if (steps[index].goesOnWith(further[next]) && !contains(reached, to)) reached.push_back(to);
                }
            }
        }
    }
    for (const std::uint64_t pair : pairs) backwards.push_back(pair << 32 | pair >> 32);
    Boards::Edges next(std::move(pairs), choices.left.size());
    const Boards::Edges back(std::move(backwards), choices.left.size());
    choices.ends = std::move(next.ends);
    choices.next = std::move(next.to);
    for (std::size_t at = 0; at < queue.size(); ++at) {
        for (const std::uint32_t before : back[queue[at]]) {
            if (choices.left[before] != BoardChoices::never) continue;
            choices.left[before] = choices.left[queue[at]] + 1;
            queue.push_back(before);
        }
    }
    return choices;
}

constexpr std::size_t firstHeroThing = 5'000'000;

// Where each thing is that a player can have an effect on, with a number that stays
// the same during a game. The heroes are the last ones.
struct Placed {
    std::size_t thing = 0;
    GridPosition3 cell {};
    int state = 0;

    bool operator==(const Placed&) const = default;
};

std::vector<Placed> placedThings(const GameState& state)
{
    // More than there are of any one kind.
    constexpr std::size_t kind = 1'000'000;
    std::vector<Placed> things;
    const auto add = [&](std::size_t of, const auto& list, const auto& stateOf) {
        for (std::size_t index = 0; index < list.size(); ++index) things.push_back({ of * kind + index, list[index].cell, stateOf(list[index]) });
    };
    const auto lost = [](const auto& unit) { return (unit.dead || unit.fallen ? 4 : 0) + unit.quarterTurns % 4; };
    add(1, state.movables, lost);
    add(2, state.enemies, lost);
    add(3, state.minecarts, [](const auto&) { return 0; });
    add(4, state.elevators, [](const auto&) { return 0; });
    for (std::size_t hero = 0; hero < state.players.size(); ++hero) {
        // Copies of a hero walk together, so what counts is how far apart they are.
        GridPosition3 cell = state.players[hero].cell;
        std::size_t first = 0;
        while (rules::playerControllerId(state, first) != rules::playerControllerId(state, hero)) ++first;
        if (const GridPosition3 origin = state.players[first].cell; first != hero)
            cell = { cell.x - origin.x, cell.y - origin.y, cell.z - origin.z };
        things.push_back({ firstHeroThing + hero, cell, 0 });
    }
    return things;
}

// Whether this is a hero that moved by itself, and not another one or a copy. The
// key that activates mirrors has no mover.
bool walksWith(const GameState& state, std::size_t hero, EntityId mover)
{
    const EntityId controller = rules::playerControllerId(state, hero);
    if (mover != invalidEntityId && controller != mover) return false;
    for (std::size_t before = 0; before < hero; ++before) {
        if (rules::playerControllerId(state, before) == controller) return false;
    }
    return true;
}

// Plays the solution with the fewest actions, for what each of them does.
void describeActions(const Puzzle& puzzle, const Positions& positions, const ActionWay& way, BoardDifficulty& difficulty)
{
    // What changes the board but is no thing, such as floor that breaks, is all one.
    constexpr std::size_t boardItself = 0;
    struct Change {
        Placed before;
        GridPosition3 after {};
    };
    std::vector<std::vector<Change>> changes(way.begins.size());
    GameplaySession session;
    session.reset(puzzle);
    (void)BoardMover::playUntilRest(puzzle, session, ' ');
    GameState before = session.state();
    std::size_t action = 0;
    for (std::size_t index = 0; index + 1 < way.positions.size(); ++index) {
        if (action + 1 < way.begins.size() && way.begins[action + 1] == index) {
            ++action;
            before = session.state();
        }
        if (difficulty.actions.size() == action) difficulty.actions.emplace_back();
        BoardAction& now = difficulty.actions[action];
        const BoardMove move = positions.moveBetween(way.positions[index], way.positions[index + 1]);
        now.keys += chooseHero(session, move) + move.key;
        const auto old = placedThings(session.state());
        const EntityId mover = move.key == 'A' ? invalidEntityId : move.hero;
        const GameState last = session.state();
        (void)BoardMover::playUntilRest(puzzle, session, move.key);
        for (const Placed& thing : placedThings(session.state())) {
            const auto was = std::ranges::find(old, thing.thing, &Placed::thing);
            if (was == old.end() || *was == thing) continue;
            if (thing.thing >= firstHeroThing && walksWith(last, thing.thing - firstHeroThing, mover)) continue;
            const auto known = std::ranges::find(changes[action], thing.thing, [](const Change& change) { return change.before.thing; });
            if (known == changes[action].end()) changes[action].push_back({ *was, thing.cell });
            else known->after = thing.cell;
        }
        const auto edges = positions.edgesFrom(way.positions[index]);
        const auto edge = static_cast<std::size_t>(std::ranges::find(edges, way.positions[index + 1]) - edges.begin());
        if (changes[action].empty() && positions.stepsFrom(way.positions[index])[edge].changes) changes[action].push_back({ { .thing = boardItself }, {} });
        now.events = eventsBetween(puzzle, before, session.state());
    }
    const auto end = placedThings(session.state());
    for (std::size_t index = 0; index < difficulty.actions.size(); ++index) {
        difficulty.keys += difficulty.actions[index].keys;
        for (const Change& change : changes[index]) {
            BoardAction::Effect& effect = difficulty.actions[index].effects.emplace_back();
            effect.thing = change.before.thing;
            const auto last = std::ranges::find(end, change.before.thing, &Placed::thing);
            if (last == end.end()) continue;
            effect.before = cellsBetween(change.before.cell, last->cell);
            effect.after = cellsBetween(change.after, last->cell);
        }
    }
}

// How hard a board is for a person. Looks around the way of a solution if there is
// more than that to look at.
std::optional<BoardDifficulty> difficultyOf(const Puzzle& puzzle, const BoardMover& mover, std::span<const GameState> solution,
    bool all, const BoardSolverOptions& options)
{
    Positions positions(puzzle, mover, options.tasks, Positions::Record::Moves);
    for (const GameState& state : solution.first(all ? 1 : solution.size())) (void)positions.add(state);
    BoardDifficulty difficulty;
    difficulty.complete = lookAtAll(positions, std::min(options.positionLimit, difficultyLimit)) && all;
    const ActionWay way = wayWithFewestActions(positions);
    if (way.positions.empty()) return std::nullopt;
    describeActions(puzzle, positions, way, difficulty);
    difficulty.wrongWay = wrongWayActions(difficulty.actions);
    difficulty.weaving = weavingOf(difficulty.actions);
    difficulty.wandering = wanderingOf(choicesOf(positions));
    difficulty.score = difficultyScore(difficulty);
    return difficulty;
}

// The boards at rest between the keys, if they solve the board.
std::vector<GameState> statesOf(const Puzzle& puzzle, std::string_view keys)
{
    GameplaySession session;
    session.reset(puzzle);
    if (!BoardMover::playUntilRest(puzzle, session, ' ')) return {};
    std::vector<GameState> states { session.state() };
    for (const char key : keys) {
        if (key == 'C') session.cycleActiveHero();
        else if (!BoardMover::playUntilRest(puzzle, session, key)) return {};
        else states.push_back(session.state());
    }
    if (!rules::isAtUnlockedEnd(puzzle, session.state())) return {};
    return states;
}

// Something that is not as it was at the start.
struct Difference {
    // The same for all that come to the same thing. A rock on a plate or in a hole
    // does something there. Anywhere else it is only out of the way.
    std::string kind;
    std::string text;
};

// By kind, and without repeats.
std::vector<Difference> differencesBetween(const Puzzle& puzzle, const BoardMover& mover, GameState before, GameState after)
{
    std::vector<Difference> differences;
    // The things that are where there was none like them, and how many went away.
    std::vector<GameState::Movable> left = mover.played(before).movables;
    std::vector<GameState::Movable> moved;
    for (const auto& thing : mover.played(after).movables) {
        const auto same = std::ranges::find(left, thing);
        if (same == left.end()) moved.push_back(thing);
        else left.erase(same);
    }
    std::map<TileType, int> outOfTheWay;
    const auto addOutOfTheWay = [&](TileType type, std::string text) {
        const std::string kind = boardSketch::nameOf(type) + " moved " + std::to_string(++outOfTheWay[type]);
        differences.push_back({ kind, std::move(text) });
    };
    for (const auto& thing : moved) {
        const auto type = std::ranges::find(left, thing.type, &GameState::Movable::type);
        if (type != left.end()) left.erase(type);
        const std::string text = boardSketch::nameOf(rotateTileType(thing.type, thing.quarterTurns)) +
            (thing.fallen ? " sunk at " : " at ") + placeOf(thing.cell);
        if (thing.fallen || puzzle.plateAt(thing.cell)) differences.push_back({ text, text });
        else addOutOfTheWay(thing.type, text);
    }
    for (const auto& thing : left) addOutOfTheWay(thing.type, boardSketch::nameOf(thing.type) + " gone");

    // And what is not a thing that can be moved. Enemies walk about anyway.
    before.movables = after.movables;
    before.players = after.players;
    for (std::size_t index = 0; index < std::min(before.enemies.size(), after.enemies.size()); ++index) {
        if (!after.enemies[index].dead) before.enemies[index] = after.enemies[index];
    }
    for (const std::string& event : eventsBetween(puzzle, before, after)) differences.push_back({ event, event });
    std::ranges::sort(differences, {}, &Difference::kind);
    return differences;
}

// The ends that need no more than others do, the shortest first. What else was
// moved on the way does not make another ending.
void describeEndings(const Puzzle& puzzle, const BoardMover& mover, const Positions& positions, std::size_t limit, BoardReport& report)
{
    struct Ending {
        std::uint32_t position = 0;
        std::vector<Difference> differences;
    };
    std::vector<Ending> all;
    std::unordered_set<std::uint32_t> seen;
    for (std::uint32_t position = 0; position < positions.size(); ++position) {
        if (positions.solved(position) && seen.insert(positions.lookOf(position)).second)
            all.push_back({ position, differencesBetween(puzzle, mover, positions.stateOf(0), positions.stateOf(position)) });
    }
    std::ranges::stable_sort(all, {}, [](const Ending& ending) { return ending.differences.size(); });
    // Each needs what the first of the two has, and the second is the shortest.
    std::vector<std::pair<const Ending*, const Ending*>> endings;
    for (const Ending& ending : all) {
        const auto inside = std::ranges::find_if(endings, [&](const auto& other) {
            return std::ranges::includes(ending.differences, other.first->differences, {}, &Difference::kind, &Difference::kind);
        });
        if (inside == endings.end()) endings.emplace_back(&ending, &ending);
        else if (ending.position < inside->second->position) inside->second = &ending;
    }
    std::ranges::sort(endings, {}, [](const auto& ending) { return ending.second->position; });
    report.endingCount = endings.size();
    for (const auto& [least, shortest] : endings | std::views::take(limit)) {
        BoardReport solution;
        describeSolution(puzzle, positions, positions.wayTo(shortest->position), nullptr, solution);
        BoardEnding& ending = report.endings.emplace_back();
        ending.moves = *solution.moves;
        ending.keys = std::move(solution.keys);
        for (const Difference& difference : shortest->differences) {
            if (findIn(least->differences, difference.kind, &Difference::kind)) ending.things.push_back(difference.text);
        }
    }
}

} // namespace

BoardReport solveBoard(const Puzzle& puzzle, const BoardSolverOptions& options)
{
    if (std::ranges::any_of(puzzle.movableTiles(), [](const auto& thing) { return tileTypeIsRobot(thing.type); }))
        throw std::runtime_error("a board with a robot never rests, so it cannot be searched");
    const BoardMover mover(puzzle);
    const auto start = mover.start();
    if (!start) throw std::runtime_error("the board never comes to rest");
    BoardReport report;
    std::vector<GameState> states;
    {
        Positions positions(puzzle, mover, options.tasks, Positions::Record::Changes);
        (void)positions.add(*start);
        report.complete = lookAtAll(positions, options.positionLimit);
        report.restless = positions.restless();
        report.positions = positions.size();

        std::optional<Boards> boards;
        if (report.complete) {
            boards.emplace(positions);
            const auto alive = boards->alive();
            report.boards = alive.size();
            report.deadBoards = static_cast<std::size_t>(std::ranges::count(alive, char { 0 }));
            if (const int changes = boards->changesToSolve(); changes != Boards::never) {
                report.changes = changes;
                // Nothing to get wrong if walking is enough.
                const double chance = changes == 0 ? 1.0 : boards->chance(changes, alive);
                report.luck = std::max(0.0, -std::log2(std::max(chance, 1e-30)));
            }
        }
        if (options.endingLimit > 0) describeEndings(puzzle, mover, positions, options.endingLimit, report);
        for (std::uint32_t position = 0; position < positions.size() && !report.moves; ++position) {
            if (!positions.solved(position)) continue;
            const auto way = positions.wayTo(position);
            describeSolution(puzzle, positions, way, boards ? &*boards : nullptr, report);
            for (const std::uint32_t step : way) states.push_back(positions.stateOf(step));
        }
    }
    const auto addDifficulty = [&] {
        if (options.difficulty && !states.empty())
            report.difficulty = difficultyOf(puzzle, mover, states, report.complete && report.positions <= difficultyLimit, options);
    };
    if (report.complete || report.solvable()) {
        addDifficulty();
        return report;
    }

    if (options.knownSolution) states = statesOf(puzzle, options.knownSolution());
    if (states.empty()) {
        Positions positions(puzzle, mover, options.tasks, Positions::Record::None);
        (void)positions.add(*start);
        for (const std::uint32_t position : lookForSolution(puzzle, positions, options.positionLimit)) states.push_back(positions.stateOf(position));
        report.positions += positions.size();
    }
    // Such a solution goes a long way round. There is a shorter one near it, and
    // maybe a yet shorter one near that.
    report.shortest = false;
    for (std::size_t before = states.size() + 1; !states.empty() && states.size() < before;) {
        before = states.size();
        Positions positions(puzzle, mover, options.tasks, Positions::Record::Moves);
        for (const GameState& state : states) (void)positions.add(state);
        (void)lookAtAll(positions, options.positionLimit);
        const auto way = shortestWay(positions);
        report.keys.clear();
        report.steps.clear();
        describeSolution(puzzle, positions, way, nullptr, report);
        states.clear();
        for (const std::uint32_t position : way) states.push_back(positions.stateOf(position));
    }
    addDifficulty();
    return report;
}

} // namespace sokoban
