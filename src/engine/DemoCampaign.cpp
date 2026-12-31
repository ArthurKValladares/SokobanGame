#include "engine/DemoCampaign.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/TileTypes.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace sokoban {
namespace {

void writeBoard(const std::filesystem::path& file, const Puzzle::Definition& definition)
{
    std::filesystem::create_directories(file.parent_path());
    atomicFile::write(file, Puzzle::fileText(Puzzle::serializeDefinition(definition)));
}

// A campaign needs an overworld. The demo never shows this one.
void writeUnseenOverworld(const std::filesystem::path& root, PuzzleId first)
{
    constexpr uint32_t width = 5;
    constexpr uint32_t height = 3;
    Puzzle::Definition world;
    world.layers = {
        std::vector<std::string>(height, std::string(width, tileTypeToChar(TileType::Ground))),
        std::vector<std::string>(height, std::string(width, tileTypeToChar(TileType::Air))),
    };
    world.layers[1][1][1] = tileTypeToChar(TileType::Player);
    world.character = CharacterType::Lorekeeper;
    world.selectors.push_back({ .id = 1, .cell = { 2, 1, 1 }, .target = first });
    writeBoard(root / "screen1.scr", world);
    writeOverworldLayout(root / "layout.json",
        { .screenWidth = width, .screenHeight = height, .screens = { { 1, "screen1.scr", {} } } });
}

} // namespace

void writeDemoCampaign(const DemoList& list, const MakerDraftStore& store,
    const std::filesystem::path& root, std::string_view build)
{
    if (const std::string problem = demoListProblem(list, true); !problem.empty()) throw std::runtime_error(problem);
    if (std::filesystem::exists(root)) {
        if (!std::filesystem::exists(demoListPath(root)))
            throw std::runtime_error("will not replace a folder that is no demo: " + root.string());
        std::filesystem::remove_all(root);
    }
    // First, so that a campaign that was left half written can be replaced.
    std::filesystem::create_directories(root);
    DemoList packaged = list;
    packaged.build = build;
    atomicFile::write(demoListPath(root), demoListText(packaged));

    for (const DemoGroup& group : list.groups) {
        for (const DemoLevel& level : group.levels) {
            const auto saved = store.findPuzzleById(level.puzzle);
            if (!saved) {
                throw std::runtime_error("the level '" + level.originalName + "' (called '" + level.name +
                    "' in the demo) is not in the Maker any more");
            }
            const Puzzle::Definition board = store.loadById(saved->id);
            // Says so now if it cannot be played.
            if (Puzzle::loadFromDefinition(board, saved->name).ends().empty())
                throw std::runtime_error("the level '" + saved->name + "' has no goal, so it cannot be solved");
            const auto file = puzzleFilePath(root, { level.number });
            writeBoard(file, board);
            writePuzzleMetadata(file, level.name, saved->soundtrack);
        }
    }
    writeUnseenOverworld(root / "overworld", { list.at({}).number });
}

} // namespace sokoban
