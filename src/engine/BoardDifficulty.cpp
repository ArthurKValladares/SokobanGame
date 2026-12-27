#include "engine/BoardDifficulty.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>

namespace sokoban {

std::span<const std::uint32_t> BoardChoices::from(std::uint32_t board) const
{
    const std::size_t begin = board == 0 ? 0 : ends[board - 1];
    return std::span(next).subspan(begin, ends[board] - begin);
}

int wrongWayActions(std::span<const BoardAction> actions)
{
    return static_cast<int>(std::ranges::count_if(actions, [](const BoardAction& action) {
        int further = 0;
        for (const auto& effect : action.effects) further += effect.after - effect.before;
        return further > 0;
    }));
}

int weavingOf(std::span<const BoardAction> actions)
{
    std::vector<std::size_t> things;
    for (const BoardAction& action : actions) {
        for (const auto& effect : action.effects) things.push_back(effect.thing);
    }
    std::ranges::sort(things);
    const auto repeated = std::ranges::unique(things);
    things.erase(repeated.begin(), repeated.end());
    if (things.size() < 2) return static_cast<int>(things.size());

    // Which things each action is about, a bit for each. Any more things than this
    // stay together with the last one.
    constexpr std::size_t most = 12;
    const std::size_t count = std::min(things.size(), most);
    std::vector<std::uint32_t> about;
    for (const BoardAction& action : actions) {
        std::uint32_t bits = 0;
        for (const auto& effect : action.effects) {
            const auto index = static_cast<std::size_t>(std::ranges::lower_bound(things, effect.thing) - things.begin());
            bits |= 1u << std::min(index, count - 1);
        }
        if (bits != 0) about.push_back(bits);
    }
    // A group that is hardly ever touched says nothing about the level, so both should
    // have a quarter of the actions, or as many as can be.
    const auto enough = static_cast<int>((about.size() + 3) / 4);
    int fewest = 0;
    int fairest = -1;
    // The last thing is always in the second group, so no split comes twice.
    for (std::uint32_t first = 1; first < 1u << (count - 1); ++first) {
        int turns = 0;
        int ofFirst = 0;
        int ofSecond = 0;
        std::optional<bool> last;
        for (const std::uint32_t bits : about) {
            const bool inFirst = (bits & first) != 0;
            const bool inSecond = (bits & ~first) != 0;
            ofFirst += inFirst;
            ofSecond += inSecond;
            // An action about both needs both in mind, so it never goes on with one.
            if (inFirst && inSecond) {
                ++turns;
                last.reset();
            } else if (last != inFirst) {
                ++turns;
                last = inFirst;
            }
        }
        const int shared = std::min({ ofFirst, ofSecond, enough });
        if (shared < fairest || (shared == fairest && turns >= fewest)) continue;
        fairest = shared;
        fewest = turns;
    }
    return fewest;
}

// This is the model of Jarusek and Pelanek ("What Determines Difficulty of
// Transport Puzzles?", 2011), who fitted it to how people solved Sokoban levels.
// Someone goes from board to board by chance, with a preference for what leads to
// the solution that grows near the end. Two of its extensions are used, which they
// describe but did not measure: boards seen before are less attractive, and some
// dead ends are entered, and left again with undo.
double wanderingOf(const BoardChoices& choices)
{
    constexpr double preference = 25.0; // theirs
    constexpr double deadEnds = 0.5; // how attractive one is beside a detour
    constexpr double undoing = 2.0; // actions that a dead end costs
    constexpr int players = 200;
    constexpr double patience = 50'000.0;

    if (choices.left[choices.start] <= 0) return 0.0;
    std::mt19937 random(7); // the same every time
    std::vector<std::uint32_t> visits(choices.left.size());
    std::vector<std::uint32_t> visited;
    std::vector<double> sums;
    double total = 0.0;
    for (int player = 0; player < players; ++player) {
        for (const std::uint32_t board : visited) visits[board] = 0;
        visited.clear();
        std::uint32_t at = choices.start;
        double steps = 0.0;
        while (choices.left[at] != 0 && steps < patience) {
            const int left = choices.left[at];
            const auto options = choices.from(at);
            sums.clear();
            double sum = 0.0;
            for (const std::uint32_t option : options) {
                const int then = choices.left[option];
                const double attraction = then == BoardChoices::never ? deadEnds * left : then < left ? then + preference : then;
                sums.push_back(sum += attraction / (1.0 + visits[option]));
            }
            const double chosen = sum * static_cast<double>(random()) / 4294967296.0;
            const auto place = std::ranges::upper_bound(sums, chosen) - sums.begin();
            const std::uint32_t to = options[std::min(static_cast<std::size_t>(place), options.size() - 1)];
            if (visits[to]++ == 0) visited.push_back(to);
            if (choices.left[to] == BoardChoices::never) {
                steps += undoing;
            } else {
                at = to;
                steps += 1.0;
            }
        }
        total += steps;
    }
    return total / players;
}

double difficultyScore(const BoardDifficulty& difficulty)
{
    // Of New 21 to 25, on average.
    constexpr double asHardAsLevelsShouldBe = 8.73;
    // A person who wanders twice as long does not find the level twice as hard, so
    // that counts in doublings. The product keeps one large number from hiding that
    // the others are small.
    const double product = (1.0 + static_cast<double>(difficulty.actions.size())) * (1.0 + difficulty.wrongWay) *
        (1.0 + difficulty.weaving) * (1.0 + std::log2(1.0 + difficulty.wandering));
    return 100.0 * std::pow(product, 0.25) / asHardAsLevelsShouldBe;
}

} // namespace sokoban
