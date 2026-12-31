#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

// A level of the demo. It is one of the Maker's, under a name of its own.
struct DemoLevel {
    // Given once and never again, so that what a player solved and said about
    // a level stays with it when the list is rearranged. It is also the
    // number of the level's puzzle in the demo's campaign.
    int number = 0;
    // The saved puzzle it is in the Maker.
    std::string puzzle;
    // What it is called there. For people who read the file or the opinions.
    std::string originalName;
    std::string name;

    bool operator==(const DemoLevel&) const = default;
};

struct DemoGroup {
    std::string name;
    std::vector<DemoLevel> levels;

    bool operator==(const DemoGroup&) const = default;
};

// Where a level is in the list.
struct DemoPlace {
    std::size_t group = 0;
    std::size_t level = 0;

    auto operator<=>(const DemoPlace&) const = default;
};

// The levels of the demo: demo/demo.json in the repository, and
// campaign/demo.json in a package, which makes it a demo.
struct DemoList {
    // Far from the shipped puzzles, some of which have ground of their own by
    // number.
    static constexpr int firstNumber = 1001;
    static constexpr std::size_t maximumNameBytes = 64;

    std::string title = "Sokoban 3D Demo";
    int nextNumber = firstNumber;
    // When the package was made. Empty in the repository.
    std::string build;
    std::vector<DemoGroup> groups;

    bool operator==(const DemoList&) const = default;

    [[nodiscard]] std::size_t levelCount() const;
    [[nodiscard]] std::optional<DemoPlace> find(int number) const;
    [[nodiscard]] bool uses(std::string_view puzzle) const;
    [[nodiscard]] const DemoLevel& at(DemoPlace place) const { return groups[place.group].levels[place.level]; }
    // The level played after this one, also if that is in another group.
    [[nodiscard]] std::optional<DemoPlace> after(DemoPlace place) const;

    // Appends a level to a group and gives it its number.
    DemoLevel& add(std::size_t group, std::string_view puzzle, std::string_view name);
};

// What is wrong with a list, or nothing. A list being edited can be saved
// while it has no levels, which `playable` does not accept.
[[nodiscard]] std::string demoListProblem(const DemoList& list, bool playable);

[[nodiscard]] std::string demoListText(const DemoList& list);
[[nodiscard]] DemoList parseDemoList(std::string_view text, bool playable);
[[nodiscard]] DemoList loadDemoList(const std::filesystem::path& file, bool playable = false);
void saveDemoList(const std::filesystem::path& file, const DemoList& list);

// The file that makes a campaign folder a demo.
[[nodiscard]] std::filesystem::path demoListPath(const std::filesystem::path& campaignRoot);

} // namespace sokoban
