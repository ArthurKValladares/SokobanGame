#pragma once

// A campaign of two puzzles with a recorded solution each, in a folder of its
// own, for the tests of routes made of solutions.
#include "engine/PuzzleCatalog.hpp"
#include "engine/Solution.hpp"
#include "engine/SolutionRoute.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace solutionRouteFixture {

using namespace sokoban;

inline void writeText(const std::filesystem::path& path, std::string_view text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) throw std::runtime_error("cannot write fixture");
}

inline std::string readText(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
}

inline void writePuzzle(const std::filesystem::path& path, const Puzzle::Definition& definition)
{
    std::string text;
    for (const auto& line : Puzzle::serializeDefinition(definition)) text += line + '\n';
    writeText(path, text);
}

struct Fixtures {
    std::filesystem::path campaignRoot;
    std::filesystem::path solutions;
    solution::Solution campaign;

    explicit Fixtures(const std::filesystem::path& root)
        : campaignRoot(root / "campaign"), solutions(root / "solutions")
    {
        const Puzzle::Definition definition { .layers = { { "..." }, { "C E" } } };
        const auto puzzle = Puzzle::loadFromDefinition(definition, "route fixture");
        writePuzzle(puzzleFilePath(campaignRoot, { 0 }), definition);
        writePuzzle(puzzleFilePath(campaignRoot, { 2 }), definition);
        std::vector<solution::TimedFrame> frames(100);
        for (auto& frame : frames) {
            frame.input.right.down = true;
            frame.elapsedSeconds = 0.02f;
        }
        frames.front().input.right.pressed = true;
        const auto draft = solution::recordTimed(puzzle, definition, frames, "draft fixture", nullptr, true);
        if (!draft.solved) throw std::runtime_error(draft.error);
        writeText(solutions / solution::fileNameFor({ 0 }), solution::serialize(draft.solution));
        frames.front().elapsedSeconds = 0.01f;
        const auto recording = solution::recordTimed(puzzle, definition, frames, "campaign fixture", nullptr, false);
        if (!recording.solved) throw std::runtime_error(recording.error);
        campaign = recording.solution;
        writeText(solutions / solution::fileNameFor({ 2 }), solution::serialize(campaign));
    }
};

} // namespace solutionRouteFixture
