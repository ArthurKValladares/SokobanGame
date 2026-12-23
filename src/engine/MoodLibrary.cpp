#include "engine/MoodLibrary.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/FileLock.hpp"
#include "engine/LightingMoodJson.hpp"
#include "engine/text/MakerText.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

auto findMood(auto& moods, std::string_view name)
{
    return std::ranges::find_if(moods, [&](const NamedLightingMood& mood) {
        return sameLightingMoodName(mood.name, name);
    });
}

std::vector<NamedLightingMood> readMoods(const std::filesystem::path& path)
{
    if (!std::filesystem::exists(path)) return {};
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Could not open the mood library.");
    const auto document = nlohmann::json::parse(input);
    if (document.at("format") != 1 || !document.at("moods").is_array()) {
        throw std::runtime_error("Unrecognized mood library format.");
    }
    std::vector<NamedLightingMood> entries;
    for (const auto& record : document.at("moods")) {
        auto mood = record.get<NamedLightingMood>();
        if (findMood(entries, mood.name) != entries.end()) {
            throw std::runtime_error("Duplicate mood name in library: " + std::string(mood.name));
        }
        entries.push_back(std::move(mood));
    }
    return entries;
}

} // namespace

MoodLibrary::MoodLibrary(std::filesystem::path path)
    : path_(std::move(path))
{
    try {
        entries_ = readMoods(path_);
    } catch (const std::exception& error) {
        status_ = trf(MakerText::CouldNotLoadMoods, { { "reason", std::string_view(error.what()) } });
    }
}

const NamedLightingMood* MoodLibrary::find(std::string_view name) const
{
    const auto entry = findMood(entries_, name);
    return entry == entries_.end() ? nullptr : &*entry;
}

const NamedLightingMood& MoodLibrary::resolve(const NamedLightingMood& embedded) const
{
    const auto* saved = find(embedded.name);
    return saved ? *saved : embedded;
}

bool MoodLibrary::save(const NamedLightingMood& mood)
{
    try {
        if (!mood.valid()) {
            throw std::runtime_error("Choose a valid custom name and lighting values.");
        }
        auto lockPath = path_;
        lockPath += ".lock";
        const FileLock lock(lockPath, "mood library");
        // Another running editor may have saved new moods since startup.
        auto entries = readMoods(path_);
        const auto existing = findMood(entries, mood.name);
        if (existing == entries.end()) {
            entries.push_back(mood);
        } else {
            *existing = mood;
        }
        const nlohmann::json document { { "format", 1 }, { "moods", entries } };
        atomicFile::write(path_, document.dump(2) + '\n');
        entries_ = std::move(entries);
        status_.clear();
        return true;
    } catch (const std::exception& error) {
        status_ = trf(MakerText::CouldNotSaveMood, { { "reason", std::string_view(error.what()) } });
        return false;
    }
}

} // namespace sokoban
