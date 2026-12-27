#include "engine/BoardPositions.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

using Word = PackedLists::Word;

class Hash {
public:
    void add(std::uint64_t value)
    {
        value_ = (value_ ^ value) * 0x9e3779b97f4a7c15ULL;
        value_ ^= value_ >> 29;
    }
    void add(GridPosition3 cell)
    {
        add(static_cast<std::uint64_t>(cell.x) ^ (static_cast<std::uint64_t>(cell.y) << 20) ^
            (static_cast<std::uint64_t>(cell.z) << 40));
    }
    [[nodiscard]] std::uint64_t value() const { return value_; }

private:
    std::uint64_t value_ = 0x51ed270b7a03f1c5ULL;
};

// Leaves out what seldom differs: equality has the last word.
std::uint64_t hashOf(const GameState& rest)
{
    Hash hash;
    for (const auto& enemy : rest.enemies) hash.add(enemy.cell);
    for (const auto& elevator : rest.elevators) hash.add(elevator.phase);
    for (const auto& cart : rest.minecarts) hash.add(cart.phase);
    for (const auto& piston : rest.pistons) hash.add(piston.extended ? 1 : 0);
    for (const auto& wardrobe : rest.wardrobes) hash.add(static_cast<std::uint64_t>(wardrobe.character));
    for (const auto* cells : { &rest.activeLevers, &rest.unlockedGates, &rest.collectedPowerups, &rest.crumbledFloors }) {
        hash.add(cells->size());
        for (const GridPosition3 cell : *cells) hash.add(cell);
    }
    return hash.value();
}

Word packed(int coordinate)
{
    if (coordinate < std::numeric_limits<std::int16_t>::min() || coordinate > std::numeric_limits<std::int16_t>::max())
        throw std::runtime_error("something is too far away from the board");
    return static_cast<Word>(static_cast<std::int16_t>(coordinate));
}

int unpacked(Word word)
{
    return static_cast<std::int16_t>(word);
}

template <class Unit>
std::optional<std::size_t> kindOf(const std::vector<Unit>& kinds, const Unit& unit)
{
    Unit kind = unit;
    kind.cell = {};
    const auto found = std::ranges::find(kinds, kind);
    return found == kinds.end() ? std::nullopt : std::optional(static_cast<std::size_t>(found - kinds.begin()));
}

template <class Unit>
bool packUnits(const std::vector<Unit>& kinds, const std::vector<Unit>& units, StatePacker::Words& words)
{
    for (const Unit& unit : units) {
        const auto kind = kindOf(kinds, unit);
        if (!kind) return false;
        words.insert(words.end(), { static_cast<Word>(*kind), packed(unit.cell.x), packed(unit.cell.y), packed(unit.cell.z) });
    }
    return true;
}

template <class Unit>
void learnUnits(std::vector<Unit>& kinds, const std::vector<Unit>& units)
{
    for (const Unit& unit : units) {
        if (kindOf(kinds, unit)) continue;
        if (kinds.size() > std::numeric_limits<Word>::max()) throw std::runtime_error("there are too many kinds of units");
        kinds.push_back(unit);
        kinds.back().cell = {};
    }
}

template <class Unit>
void unpackUnits(const std::vector<Unit>& kinds, std::span<const Word> words, std::vector<Unit>& units)
{
    units.resize(words.size() / 4);
    for (Unit& unit : units) {
        unit = kinds[words[0]];
        unit.cell = { unpacked(words[1]), unpacked(words[2]), unpacked(words[3]) };
        words = words.subspan(4);
    }
}

// Takes the units out of a state for as long as it lives.
class Rest {
public:
    explicit Rest(GameState& state)
        : state_(state), heroes_(std::exchange(state.players, {})), things_(std::exchange(state.movables, {}))
    {
    }
    ~Rest()
    {
        state_.players = std::move(heroes_);
        state_.movables = std::move(things_);
    }
    Rest(const Rest&) = delete;
    Rest& operator=(const Rest&) = delete;

    [[nodiscard]] const GameState& state() const { return state_; }
    [[nodiscard]] const std::vector<GameState::Movable>& things() const { return things_; }

private:
    GameState& state_;
    std::vector<GameState::Player> heroes_;
    std::vector<GameState::Movable> things_;
};

} // namespace

std::size_t PackedLists::slotOf(std::span<const Word> words) const
{
    Hash hash;
    for (const Word word : words) hash.add(word);
    std::size_t slot = static_cast<std::size_t>(hash.value()) & (slots_.size() - 1);
    while (slots_[slot] != none && !std::ranges::equal((*this)[slots_[slot]], words)) slot = (slot + 1) & (slots_.size() - 1);
    return slot;
}

std::uint32_t PackedLists::find(std::span<const Word> words) const
{
    return slots_.empty() ? none : slots_[slotOf(words)];
}

std::uint32_t PackedLists::add(std::span<const Word> words)
{
    if (slots_.size() <= 2 * ends_.size()) {
        slots_.assign(std::max<std::size_t>(64, 2 * slots_.size()), none);
        for (std::uint32_t index = 0; index < ends_.size(); ++index) slots_[slotOf((*this)[index])] = index;
    }
    std::uint32_t& slot = slots_[slotOf(words)];
    if (slot == none) {
        slot = static_cast<std::uint32_t>(ends_.size());
        words_.insert(words_.end(), words.begin(), words.end());
        ends_.push_back(words_.size());
    }
    return slot;
}

std::span<const Word> PackedLists::operator[](std::uint32_t index) const
{
    const std::size_t begin = index == 0 ? 0 : ends_[index - 1];
    return std::span(words_).subspan(begin, ends_[index] - begin);
}

std::optional<std::uint32_t> StatePacker::findRest(const GameState& rest) const
{
    const auto [begin, end] = restsByHash_.equal_range(hashOf(rest));
    const auto found = std::find_if(begin, end, [&](const auto& entry) { return rests_[entry.second] == rest; });
    return found == end ? std::nullopt : std::optional(found->second);
}

bool StatePacker::packLayout(GameState& state, Words& words) const
{
    words.clear();
    const Rest rest(state);
    const auto index = findRest(rest.state());
    if (!index) return false;
    words.push_back(static_cast<Word>(*index & 0xffff));
    words.push_back(static_cast<Word>(*index >> 16));
    return packUnits(things_, rest.things(), words);
}

bool StatePacker::packHeroes(const std::vector<GameState::Player>& heroes, Words& words) const
{
    words.clear();
    return packUnits(heroes_, heroes, words);
}

void StatePacker::learn(GameState& state)
{
    learnUnits(heroes_, state.players);
    learnUnits(things_, state.movables);
    const Rest rest(state);
    if (findRest(rest.state())) return;
    restsByHash_.emplace(hashOf(rest.state()), static_cast<std::uint32_t>(rests_.size()));
    rests_.push_back(rest.state());
}

void StatePacker::unpackLayout(std::span<const Word> words, GameState& state) const
{
    std::vector<GameState::Player> heroes = std::exchange(state.players, {});
    std::vector<GameState::Movable> things = std::exchange(state.movables, {});
    state = rests_[words[0] | static_cast<std::uint32_t>(words[1]) << 16];
    unpackUnits(things_, words.subspan(2), things);
    state.players = std::move(heroes);
    state.movables = std::move(things);
}

void StatePacker::unpackHeroes(std::span<const Word> words, std::vector<GameState::Player>& heroes) const
{
    unpackUnits(heroes_, words, heroes);
}

std::size_t PositionIndex::Table::slotOf(std::uint32_t heroes) const
{
    std::size_t slot = (heroes * 0x9e3779b1U >> 7) & (slots.size() - 1);
    while (slots[slot].position != none && slots[slot].heroes != heroes) slot = (slot + 1) & (slots.size() - 1);
    return slot;
}

std::uint32_t PositionIndex::find(std::uint32_t layout, std::uint32_t heroes) const
{
    if (layout >= tables_.size() || tables_[layout].slots.empty()) return none;
    const Table& table = tables_[layout];
    return table.slots[table.slotOf(heroes)].position;
}

void PositionIndex::add(std::uint32_t layout, std::uint32_t heroes, std::uint32_t position)
{
    if (layout >= tables_.size()) tables_.resize(std::size_t { layout } + 1);
    Table& table = tables_[layout];
    if (4 * (std::size_t { table.used } + 1) > 3 * table.slots.size()) {
        const std::vector<Slot> old = std::exchange(table.slots, std::vector<Slot>(std::max<std::size_t>(4, 2 * table.slots.size())));
        for (const Slot& slot : old) {
            if (slot.position != none) table.slots[table.slotOf(slot.heroes)] = slot;
        }
    }
    table.slots[table.slotOf(heroes)] = { heroes, position };
    ++table.used;
}

} // namespace sokoban
