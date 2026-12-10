#include "engine/SolutionCoverage.hpp"

#include "engine/Puzzle.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/Solution.hpp"

#include <nlohmann/json.hpp>

#include <charconv>
#include <exception>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace sokoban::solution {
namespace {

std::string readText(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("cannot read " + path.string());
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

std::string puzzleName(PuzzleId location)
{
    return "puzzle" + std::to_string(location.value);
}

struct Draft {
    std::uint64_t digest = 0;
    std::string reason;
};

std::map<PuzzleId, Draft> readDrafts(const std::filesystem::path& path)
{
    std::map<PuzzleId, Draft> drafts;
    if (!std::filesystem::exists(path)) return drafts;
    const auto json = nlohmann::json::parse(readText(path));
    if (!json.is_object() || json.size() != 2 || (json.at("format") != 1 && json.at("format") != 2) ||
        !json.at("drafts").is_array()) {
        throw std::runtime_error("expected a supported format and a drafts array");
    }
    const bool legacy = json.at("format") == 1;
    const auto idValue = [](const nlohmann::json& field) {
        if (!field.is_number_integer() || field < 0 || field > std::numeric_limits<int>::max())
            throw std::runtime_error("draft puzzle ID must be a nonnegative integer");
        return field.get<int>();
    };
    for (const auto& item : json.at("drafts")) {
        if (!item.is_object() || item.size() != (legacy ? 4U : 3U))
            throw std::runtime_error("draft needs puzzle, puzzle-digest and reason");
        const auto puzzle = legacy
            ? legacyPuzzleId(idValue(item.at("level")), idValue(item.at("screen")))
            : PuzzleId { idValue(item.at("puzzle")) };
        Draft draft;
        draft.reason = item.at("reason").get<std::string>();
        if (draft.reason.find_first_not_of(" \t\r\n") == std::string::npos) {
            throw std::runtime_error("draft needs a nonempty reason");
        }
        const auto digest = item.at(legacy ? "level-digest" : "puzzle-digest").get<std::string>();
        const auto [end, error] = std::from_chars(
            digest.data(), digest.data() + digest.size(), draft.digest, 16);
        if (digest.size() != 16 || error != std::errc { } ||
            end != digest.data() + digest.size()) {
            throw std::runtime_error(
                "draft puzzle-digest must be 16 hex digits");
        }
        if (!drafts.emplace(puzzle, std::move(draft))
                 .second) {
            throw std::runtime_error("duplicate draft location");
        }
    }
    return drafts;
}

} // namespace

CoverageReport auditCoverage(
    const std::filesystem::path& campaignRoot,
    const std::filesystem::path& solutionsDir)
{
    CoverageReport report;
    const auto coveragePath = solutionsDir / "coverage.json";
    std::map<PuzzleId, Draft> drafts;
    try {
        drafts = readDrafts(coveragePath);
    } catch (const std::exception& error) {
        report.errors.push_back("coverage.json: " + std::string(error.what()));
    }
    std::map<std::filesystem::path, Solution> recordings;
    if (std::filesystem::is_directory(solutionsDir)) {
        for (const auto& entry :
             std::filesystem::directory_iterator(solutionsDir)) {
            if (!entry.is_regular_file() ||
                entry.path().extension() != ".solution") {
                continue;
            }
            try {
                recordings.emplace(entry.path(), parse(readText(entry.path())));
            } catch (const std::exception& error) {
                report.errors.push_back(
                    entry.path().filename().string() + ": " + error.what());
            }
        }
    }
    std::optional<AnimationCatalog> animations;
    if (!recordings.empty()) {
        try {
            animations = loadReplayAnimationCatalog(campaignRoot.parent_path() / "assets");
        } catch (const std::exception& error) {
            report.errors.push_back("Could not load animations for timed solutions: " + std::string(error.what()));
        }
    }
    std::map<PuzzleId, std::filesystem::path> puzzles;
    try {
        for (const auto& puzzle : loadPuzzleCatalog(campaignRoot).puzzles)
            puzzles.emplace(puzzle.id, puzzle.path);
    } catch (const std::exception& error) {
        report.errors.push_back(error.what());
    }
    report.puzzles = puzzles.size();
    if (puzzles.empty()) report.errors.push_back("no puzzles found");
    std::set<std::filesystem::path> used;
    for (const auto& [key, path] : puzzles) {
        const auto name = puzzleName(key);
        try {
            const auto definition = Puzzle::loadDefinitionFromFile(path);
            const auto digest = puzzleDigest(definition);
            const auto exemption = drafts.find(key);
            bool isDraft = false;
            if (exemption != drafts.end()) {
                if (exemption->second.digest != digest) {
                    report.errors.push_back(
                        name +
                        ": draft changed; review its coverage exception");
                } else {
                    isDraft = true;
                    ++report.drafts;
                    report.notes.push_back(
                        name + ": draft: " + exemption->second.reason);
                }
            }
            bool matched = false;
            bool allPassed = true;
            for (const auto& [file, recording] : recordings) {
                if (recording.puzzleDigest != digest) continue;
                matched = true;
                used.insert(file);
                const auto result = replay(
                    Puzzle::loadFromDefinition(definition, name), recording,
                    animations ? &*animations : nullptr);
                if (!result.passed) {
                    allPassed = false;
                    report.errors.push_back(
                        name + " (" + file.filename().string() +
                        "): " + result.message);
                }
            }
            if (matched) {
                if (allPassed) ++report.replayed;
            } else if (!isDraft) {
                report.errors.push_back(
                    name + ": missing current recording (digest " +
                    digestText(digest) + "); solve and re-record this puzzle");
            }
        } catch (const std::exception& error) {
            report.errors.push_back(name + ": " + error.what());
        }
    }
    for (const auto& [key, draft] : drafts) {
        (void)draft;
        if (!puzzles.contains(key)) {
            report.errors.push_back(
                puzzleName(key) +
                ": coverage exception names a missing puzzle");
        }
    }
    for (const auto& [file, recording] : recordings) {
        (void)recording;
        if (!used.contains(file)) {
            report.notes.push_back(
                file.filename().string() + ": matches no current puzzle");
        }
    }
    return report;
}

} // namespace sokoban::solution
