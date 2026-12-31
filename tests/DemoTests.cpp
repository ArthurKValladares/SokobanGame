// The list of the demo's levels, the campaign made from it, and what its
// players say about them.

#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/BoardSketch.hpp"
#include "engine/DemoCampaign.hpp"
#include "engine/DemoList.hpp"
#include "engine/DemoOpinions.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/PuzzleCatalog.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using namespace sokoban;
using Json = nlohmann::json;

DemoList twoGroups()
{
    DemoList list { .title = "A Demo" };
    list.groups = { { .name = "First", .levels = {} }, { .name = "Empty", .levels = {} },
        { .name = "Last", .levels = {} } };
    list.add(0, "one", "Regular One").name = "Easy One";
    list.add(0, "two", "Regular Two");
    list.add(2, "three", "Regular Three");
    return list;
}

void testListKeepsItsLevels()
{
    TEST("a list of levels");
    DemoList list = twoGroups();
    CHECK(list.levelCount() == 3 && list.nextNumber == DemoList::firstNumber + 3);
    CHECK(list.groups[0].levels[0].originalName == "Regular One");
    CHECK(list.uses("two") && !list.uses("four"));
    CHECK(list.find(1003) == DemoPlace({ 2, 0 }) && !list.find(1004));
    CHECK(list.after({ 0, 0 }) == DemoPlace({ 0, 1 }));
    // The next group with any levels.
    CHECK(list.after({ 0, 1 }) == DemoPlace({ 2, 0 }) && !list.after({ 2, 0 }));

    const ScopedTestDirectory temp("demo_list");
    const auto file = temp.path() / "demo" / "demo.json";
    saveDemoList(file, list);
    CHECK(loadDemoList(file) == list);

    // A number is not given again to another level.
    list.groups[2].levels.clear();
    CHECK(list.add(0, "four", "Four").number == 1004);

    CHECK(demoListProblem(list, false).empty());
    CHECK(demoListProblem(list, true).find("Empty") != std::string::npos);
    checkThrows([&] { (void)loadDemoList(file, true); }, "a group without levels cannot be packaged");
    checkThrows([&] { (void)loadDemoList(temp.path() / "none.json"); }, "a missing file");
    CHECK(!demoListProblem({}, true).empty() && demoListProblem({}, false).empty());

    const auto broken = [&](auto&& change) {
        DemoList changed = twoGroups();
        change(changed);
        return !demoListProblem(changed, false).empty();
    };
    CHECK(broken([](DemoList& each) { each.groups[0].levels[0].name = "  "; }));
    CHECK(broken([](DemoList& each) { each.groups[0].name = "two\nlines"; }));
    CHECK(broken([](DemoList& each) { each.title = std::string(65, 'x'); }));
    CHECK(broken([](DemoList& each) { each.groups[0].levels[0].puzzle = "two"; }));
    CHECK(broken([](DemoList& each) { each.groups[0].levels[0].number = 1002; }));
    CHECK(broken([](DemoList& each) { each.nextNumber = 1002; }));
}

void testCampaignOfAList()
{
    TEST("the campaign of a demo");
    const ScopedTestDirectory temp("demo_campaign");
    std::filesystem::create_directories(temp.path() / "drafts");
    const MakerDraftStore store(temp.path() / "drafts");
    const auto one = store.save("Regular One", boardSketch::parse("board\nC.E\n"));
    const auto two = store.save("Regular Two", boardSketch::parse("board\nCRE\n"));
    DemoList list { .title = "A Demo" };
    list.groups = { { .name = "Only", .levels = {} } };
    list.add(0, two.id, two.name).name = "Push It";
    list.add(0, one.id, one.name);

    const auto root = temp.path() / "campaign";
    writeDemoCampaign(list, store, root, "today");
    const PuzzleCatalog catalog = loadPuzzleCatalog(root, PuzzleCatalogEntries::RejectUnrelated);
    CHECK(catalog.puzzles.size() == 2);
    const auto* pushed = catalog.find({ 1001 });
    CHECK(pushed != nullptr && pushed->name == "Push It");
    CHECK(pushed != nullptr &&
        Puzzle::loadDefinitionFromFile(pushed->path).layers == store.loadById(two.id).layers);
    CHECK(loadDemoList(demoListPath(root), true).build == "today");
    CHECK(std::filesystem::is_regular_file(root / "overworld" / "layout.json"));

    // Again, with a level fewer.
    list.groups[0].levels.pop_back();
    writeDemoCampaign(list, store, root, "later");
    CHECK(loadPuzzleCatalog(root).puzzles.size() == 1);

    store.deletePuzzle(two.id);
    checkThrows([&] { writeDemoCampaign(list, store, temp.path() / "other", ""); }, "a level that was deleted");
    std::filesystem::create_directories(temp.path() / "mine");
    checkThrows([&] { writeDemoCampaign(list, store, temp.path() / "mine", ""); }, "a folder that is no demo");
}

void testOpinionsAreKept()
{
    TEST("opinions");
    const ScopedTestDirectory temp("demo_opinions");
    const auto file = temp.path() / "saves" / "opinions.json";
    const DemoOpinion full { .level = 1001, .good = 5, .difficult = 2, .text = "Nice\n\"walls\" \xc3\xa9" };
    {
        DemoOpinions opinions(file);
        opinions.keep({ .level = 1002 });
        CHECK(!std::filesystem::exists(file));
        opinions.keep(full);
        opinions.keep({ .level = 1003, .good = 1 });
        // It takes the place of the one before, and nothing removes it.
        opinions.keep({ .level = 1003, .difficult = 4 });
        CHECK(!opinions.find(1003)->good && opinions.find(1003)->difficult == 4);
    }
    DemoOpinions opinions(file);
    CHECK(opinions.find(1001) != nullptr && *opinions.find(1001) == full);
    CHECK(opinions.find(1002) == nullptr && opinions.countIn(twoGroups()) == 2);

    const std::vector<DemoResult> solved { { 1001, 12, 65.4 } };
    const Json shared = Json::parse(sharedOpinionsText(twoGroups(), opinions, solved, "now"));
    CHECK(shared["demo"] == "A Demo" && shared["shared"] == "now" && shared["levelsInDemo"] == 3);
    CHECK(shared["opinions"].size() == 2);
    const Json& first = shared["opinions"][0];
    CHECK(first["group"] == "First" && first["level"] == "Easy One" && first["originalName"] == "Regular One");
    CHECK(first["puzzle"] == "one" && first["howGood"] == 5 && first["howDifficult"] == 2);
    CHECK(first["opinion"] == full.text && first["solved"] == true);
    CHECK(first["bestMoves"] == 12 && first["bestSeconds"] == 65);
    const Json& second = shared["opinions"][1];
    CHECK(second["level"] == "Regular Three" && second["howGood"].is_null() && second["solved"] == false);

    opinions.keep({ .level = 1001 });
    CHECK(opinions.find(1001) == nullptr && DemoOpinions(file).find(1001) == nullptr);

    std::ofstream(file, std::ios::binary) << R"({"format":1,"opinions":[{"level":1,"good":9}]})";
    CHECK(DemoOpinions(file).countIn(twoGroups()) == 0);
    CHECK(!std::filesystem::exists(file) && std::filesystem::exists(file.string() + ".unreadable"));
}

} // namespace

int main()
{
    testListKeepsItsLevels();
    testCampaignOfAList();
    testOpinionsAreKept();
    std::cout << (checks - failures) << '/' << checks << " demo checks passed\n";
    return failures == 0 ? 0 : 1;
}
