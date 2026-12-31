#include "engine/DemoList.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/JsonFields.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace sokoban {
namespace {

struct ListStyle {
    static constexpr bool omitsEmpty = false;
    static constexpr bool checksWriting = false;
    static constexpr bool sortsNames = false;
};

constexpr int listFormat = 1;

} // namespace

template <class Archive>
void fields(Archive& json, Field<Archive, DemoLevel>& level)
{
    json("number", level.number);
    json("puzzle", level.puzzle);
    json("originalName", level.originalName);
    json("name", level.name);
}

template <class Archive>
void fields(Archive& json, Field<Archive, DemoGroup>& group)
{
    json("name", group.name);
    json("levels", group.levels);
}

template <class Archive>
void fields(Archive& json, Field<Archive, DemoList>& list)
{
    int format = listFormat;
    json("format", format);
    json.check(format == listFormat, "is from another version of the game");
    json("title", list.title);
    json("nextNumber", list.nextNumber);
    json.optional("build", list.build);
    json("groups", list.groups);
}

std::size_t DemoList::levelCount() const
{
    std::size_t count = 0;
    for (const DemoGroup& group : groups) count += group.levels.size();
    return count;
}

std::optional<DemoPlace> DemoList::find(int number) const
{
    for (std::size_t group = 0; group < groups.size(); ++group) {
        const auto& levels = groups[group].levels;
        const auto level = std::ranges::find(levels, number, &DemoLevel::number);
        if (level != levels.end()) return DemoPlace { group, static_cast<std::size_t>(level - levels.begin()) };
    }
    return std::nullopt;
}

bool DemoList::uses(std::string_view puzzle) const
{
    return std::ranges::any_of(groups, [&](const DemoGroup& group) {
        return std::ranges::find(group.levels, puzzle, &DemoLevel::puzzle) != group.levels.end();
    });
}

std::optional<DemoPlace> DemoList::after(DemoPlace place) const
{
    ++place.level;
    while (place.group < groups.size() && place.level >= groups[place.group].levels.size()) {
        ++place.group;
        place.level = 0;
    }
    return place.group < groups.size() ? std::optional(place) : std::nullopt;
}

DemoLevel& DemoList::add(std::size_t group, std::string_view puzzle, std::string_view name)
{
    return groups.at(group).levels.emplace_back(DemoLevel {
        .number = nextNumber++,
        .puzzle = std::string(puzzle),
        .originalName = std::string(name),
        .name = std::string(name),
    });
}

std::string demoListProblem(const DemoList& list, bool playable)
{
    const auto nameProblem = [](std::string_view name, const std::string& what) -> std::string {
        if (name.find_first_not_of(' ') == std::string_view::npos) return what + " needs a name.";
        if (name.size() > DemoList::maximumNameBytes) return "The name of " + what + " is too long.";
        if (!isSingleLineText(name)) return "The name of " + what + " has to be text on one line.";
        return {};
    };
    if (auto problem = nameProblem(list.title, "the demo"); !problem.empty()) return problem;
    std::set<int> numbers;
    std::set<std::string_view> puzzles;
    for (std::size_t index = 0; index < list.groups.size(); ++index) {
        const DemoGroup& group = list.groups[index];
        if (auto problem = nameProblem(group.name, "group " + std::to_string(index + 1)); !problem.empty())
            return problem;
        for (const DemoLevel& level : group.levels) {
            const std::string what = "the level '" + level.originalName + "'";
            if (auto problem = nameProblem(level.name, what); !problem.empty()) return problem;
            if (level.puzzle.empty()) return what + " is no saved level.";
            if (!puzzles.insert(level.puzzle).second) return what + " is in the demo twice.";
            if (level.number < DemoList::firstNumber || level.number >= list.nextNumber ||
                !numbers.insert(level.number).second)
                return what + " needs a number of its own.";
        }
        if (playable && group.levels.empty()) return "The group '" + group.name + "' has no levels.";
    }
    if (playable && numbers.empty()) return "The demo has no levels.";
    return {};
}

std::string demoListText(const DemoList& list)
{
    std::string text;
    writeJson<ListStyle>(text, list, { nullptr, "demo" });
    // One property a line, for people and for version control.
    return nlohmann::ordered_json::parse(text).dump(2) + '\n';
}

DemoList parseDemoList(std::string_view text, bool playable)
{
    DemoList list;
    readJson<ListStyle>(nlohmann::json::parse(text), list, { nullptr, "demo" });
    if (const std::string problem = demoListProblem(list, playable); !problem.empty())
        throw std::runtime_error(problem);
    return list;
}

DemoList loadDemoList(const std::filesystem::path& file, bool playable)
{
    std::ifstream input(file, std::ios::binary);
    const std::string text { std::istreambuf_iterator<char>(input), {} };
    if (!input) throw std::runtime_error("cannot read the demo's levels: " + file.string());
    try {
        return parseDemoList(text, playable);
    } catch (const std::exception& error) {
        throw std::runtime_error(file.string() + ": " + error.what());
    }
}

void saveDemoList(const std::filesystem::path& file, const DemoList& list)
{
    if (const std::string problem = demoListProblem(list, false); !problem.empty())
        throw std::runtime_error(problem);
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path());
    atomicFile::write(file, demoListText(list));
}

std::filesystem::path demoListPath(const std::filesystem::path& campaignRoot)
{
    return campaignRoot / "demo.json";
}

} // namespace sokoban
