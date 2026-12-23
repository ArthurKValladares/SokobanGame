#include "TestHarness.hpp"
#include "ScopedTestDirectory.hpp"

#include "engine/PuzzleCatalog.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

void testIndependentPuzzles()
{
    using namespace sokoban;
    namespace fs = std::filesystem;
    TEST("independent puzzles have stable sparse IDs and names");
    const ScopedTestDirectory temp("sokoban-puzzle-catalog");
    const auto root = temp.path();
    const auto first = puzzleFilePath(root, {2});
    const auto second = puzzleFilePath(root, {42});
    fs::create_directories(first.parent_path());
    std::ofstream(first) << "...\n C \n";
    std::ofstream(second) << "...\n C \n";
    writePuzzleName(second, "Arrival");
    const auto catalog = loadPuzzleCatalog(root, PuzzleCatalogEntries::RejectUnrelated);
    CHECK((catalog.ids() == std::vector<PuzzleId>{ {2}, {42} }));
    CHECK(catalog.find({42})->name == "Arrival");
    CHECK(catalog.find({2})->name.empty());
    CHECK(catalog.find({3}) == nullptr);
    CHECK(puzzleIdFromPath(second) == PuzzleId{42});
    CHECK(puzzleIdFromPath("a/puzzles/puzzle0.scr") == PuzzleId{0});
    CHECK(puzzleIdFromPath("a/puzzles//puzzle7.scr") == PuzzleId{7});
    CHECK(puzzleIdFromPath("puzzles/puzzle7.scr") == PuzzleId{7});
    CHECK(puzzleIdFromPath("a/level1/screen2.scr") == legacyPuzzleId(1, 2));
    for (const char* other : { "", "puzzle7.scr", "a/puzzle7.scr", "a/puzzles/puzzle07.scr",
             "a/puzzles/puzzle-1.scr", "a/puzzles/puzzle.scr", "a/puzzles/puzzle7.json",
             "a/puzzles/puzzle7.scr/", "a/puzzles/puzzle99999999999.scr",
             "a/puzzles/puzzle0000000000000000000000000000000000000000001.scr" })
        CHECK(!puzzleIdFromPath(other));
    fs::remove(first);
    CHECK(loadPuzzleCatalog(root).find({42})->path == second);
    fs::rename(second, second.parent_path() / "puzzle042.scr");
    checkThrows([&]{ (void)loadPuzzleCatalog(root); }, "padded puzzle ID");
}

void testLegacyCatalog()
{
    using namespace sokoban;
    namespace fs = std::filesystem;
    TEST("legacy catalog returns independent puzzles without mutating the project");
    const ScopedTestDirectory temp("sokoban-legacy-catalog");
    const auto directory = temp.path() / "level0";
    fs::create_directories(directory);
    std::ofstream(directory / "screen0.scr") << ".\nC\n";
    std::ofstream(directory / "screen1.scr") << ".\nC\n";
    std::ofstream(directory / "metadata.json") << R"({"format":1,"name":"Forest","screens":["","Clearing"]})";
    const auto catalog = loadPuzzleCatalog(temp.path());
    CHECK(catalog.find(legacyPuzzleId(0,0))->name == "Forest");
    CHECK(catalog.find(legacyPuzzleId(0,1))->name == "Clearing");
    CHECK(legacyPuzzleId(1,0) != legacyPuzzleId(0,1));
    CHECK(!tryLegacyPuzzleId(-1,0));
    CHECK(!tryLegacyPuzzleId(2147483647,2147483647));
}

} // namespace

int main()
{
    testIndependentPuzzles();
    testLegacyCatalog();
    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << checks << " checks passed\n";
    return 0;
}
