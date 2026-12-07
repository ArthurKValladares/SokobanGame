#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/MoodLibrary.hpp"

#include <fstream>

namespace {

using namespace sokoban;

void savedMoodsSurviveReopeningAndUpdating()
{
    TEST("savedMoodsSurviveReopeningAndUpdating");
    ScopedTestDirectory directory("lighting-moods");
    const auto file = directory.path() / "settings" / "lighting-moods.json";
    MoodLibrary first(file);
    MoodLibrary second(file);
    CHECK(first.entries().empty());
    NamedLightingMood dawn { "Autumn dawn", paletteFor(LightingMood::GoldenHour) };
    dawn.palette.skyTint.x = 1.75f;
    const NamedLightingMood embedded = dawn;
    const NamedLightingMood storm { "Tempest", paletteFor(LightingMood::Overcast) };
    CHECK(first.save(dawn));
    CHECK(second.save(storm));
    CHECK(second.entries() == std::vector<NamedLightingMood>({ dawn, storm }));

    dawn.name = "Autumn Dawn";
    dawn.palette.sunIntensity = 0.85f;
    dawn.palette.groundFog = 1.0f;
    dawn.palette.groundFogColor = { 0.2f, 0.3f, 0.65f };
    CHECK(first.save(dawn));
    CHECK(first.entries() == std::vector<NamedLightingMood>({ dawn, storm }));
    const MoodLibrary reopened(file);
    CHECK(reopened.entries() == first.entries());
    CHECK(reopened.resolve(embedded).palette.groundFog == 1.0f);
    CHECK(reopened.resolve(embedded).palette.groundFogColor == dawn.palette.groundFogColor);

    auto reserved = dawn;
    reserved.name = "dAyLiGhT";
    CHECK(!first.save(reserved));
    CHECK(!first.status().empty());
    CHECK(MoodLibrary(file).entries() == reopened.entries());
}

void failedSavePreservesSavedMoods()
{
    TEST("failedSavePreservesSavedMoods");
    ScopedTestDirectory directory("lighting-moods");
    const auto file = directory.path() / "lighting-moods.json";
    MoodLibrary library(file);
    const NamedLightingMood frost { "Frost", paletteFor(LightingMood::Moonlight) };
    CHECK(library.save(frost));
    auto edited = frost;
    edited.palette.ambientIntensity = 1.3f;
    atomicFile::failWriteAfterForTesting(0, std::errc::no_space_on_device);
    CHECK(!library.save(edited));
    CHECK(library.entries() == std::vector<NamedLightingMood> { frost });
    CHECK(MoodLibrary(file).entries() == library.entries());
    CHECK(library.save(edited));

    std::ofstream(file) << "{incomplete";
    MoodLibrary corrupt(file);
    CHECK(!corrupt.status().empty());
    CHECK(!corrupt.save(frost));
    std::ifstream input(file);
    std::string original;
    std::getline(input, original);
    CHECK(original == "{incomplete");
}

} // namespace

int main()
{
    savedMoodsSurviveReopeningAndUpdating();
    failedSavePreservesSavedMoods();
    return failures == 0 ? 0 : 1;
}
