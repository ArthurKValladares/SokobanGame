#pragma once

#include "engine/DemoList.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

// What a player of the demo thinks of a level.
struct DemoOpinion {
    static constexpr int lowestRating = 1;
    static constexpr int highestRating = 5;
    static constexpr std::size_t maximumTextBytes = 4000;

    int level = 0;
    // From 1 to 5, or nothing where the player did not say.
    std::optional<int> good;
    std::optional<int> difficult;
    std::string text;

    bool operator==(const DemoOpinion&) const = default;
    [[nodiscard]] bool empty() const { return !good && !difficult && text.empty(); }
};

// How the player did in a level, to go with the opinion.
struct DemoResult {
    int level = 0;
    std::optional<int> bestMoves;
    std::optional<double> bestSeconds;
};

// The opinions of the player, kept in a file.
class DemoOpinions {
public:
    // A file that cannot be read is set aside, and the player starts over.
    explicit DemoOpinions(std::filesystem::path file);

    [[nodiscard]] const DemoOpinion* find(int level) const;
    // How many there are of levels in the list.
    [[nodiscard]] std::size_t countIn(const DemoList& list) const;
    // Keeps an opinion in place of the one before. An empty one removes that.
    // Throws if the file cannot be written, but still remembers it.
    void keep(const DemoOpinion& opinion);

private:
    std::filesystem::path file_;
    std::vector<DemoOpinion> opinions_;
};

// All opinions as one JSON file, for the player to send to whoever made the
// demo. It says everything about the levels that a reader needs.
[[nodiscard]] std::string sharedOpinionsText(const DemoList& list, const DemoOpinions& opinions,
    std::span<const DemoResult> solved, std::string_view when);

} // namespace sokoban
