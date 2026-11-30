// Holds the CPU twin of the sky's clouds to the shader it mirrors, and
// checks what the cloud light relies on the clouds for.
//
// shaders/include/SkyCloudLayer.glsl draws the clouds and cuts the cloud
// light from them; engine/render/SkyCloudLayer.hpp repeats it for what has
// to know on the CPU where the sun falls. The constants the two share are
// read out of the shader's text here, as draw_mode reads DrawMode.glsl: a
// value the shader folds into its arithmetic never reaches SPIR-V in a form
// worth reading back. The arithmetic itself is compared through a rendered
// frame, by the cloud_light regression.

#include "TestHarness.hpp"

#include "engine/render/SkyCloudLayer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#ifndef SOKOBAN_TEST_SHADER_INCLUDE_DIR
#error "SOKOBAN_TEST_SHADER_INCLUDE_DIR must name the shared shader header directory"
#endif

namespace {

using namespace sokoban;

// Every `const float|vec2|int skyCloudNAME[...] = ...;` the header declares,
// as the numbers in its initializer, in order. A declaration may run over
// several lines. Only literals with a decimal point count as numbers, which
// is what keeps the 2 of `vec2` out; an int constant is read apart.
std::map<std::string, std::vector<double>> parseGlslConstants(
    const std::filesystem::path& path)
{
    std::map<std::string, std::vector<double>> values;
    std::ifstream file(path);
    if (!file) {
        return values;
    }
    const std::string text {
        std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    const std::regex declaration {
        R"(const\s+(float|vec2|int)\s+(skyCloud[A-Za-z0-9_]*)\s*(\[[^\]]*\])?\s*=\s*([^;]+);)"
    };
    const std::regex real { R"(-?[0-9]+\.[0-9]+)" };
    const std::regex whole { R"(-?[0-9]+)" };
    for (std::sregex_iterator match(text.begin(), text.end(), declaration), end;
         match != end; ++match) {
        const std::string initializer = (*match)[4].str();
        const std::regex& number = (*match)[1].str() == "int" ? whole : real;
        std::vector<double> numbers;
        for (std::sregex_iterator found(
                 initializer.begin(), initializer.end(), number);
             found != end; ++found) {
            numbers.push_back(std::stod(found->str()));
        }
        values[(*match)[2].str()] = std::move(numbers);
    }
    return values;
}

bool sameNumbers(const std::vector<double>& actual, std::vector<double> expected)
{
    if (actual.size() != expected.size()) {
        return false;
    }
    for (std::size_t index = 0; index < actual.size(); ++index) {
        // A float, and the decimal the shader spells it with.
        if (static_cast<float>(actual[index]) !=
            static_cast<float>(expected[index])) {
            return false;
        }
    }
    return true;
}

void testTheShaderAndTheTwinShareTheirConstants()
{
    TEST("theShaderAndTheTwinShareTheirConstants");
    const std::filesystem::path header =
        std::filesystem::path(SOKOBAN_TEST_SHADER_INCLUDE_DIR) /
        "SkyCloudLayer.glsl";
    const auto glsl = parseGlslConstants(header);
    CHECK(!glsl.empty());
    if (glsl.empty()) {
        std::cerr << "  no skyCloud constants found in " << header.string()
                  << ". The parser wants `const float skyCloudName = 1.0;`"
                     " or an array of them.\n";
        return;
    }

    std::map<std::string, std::vector<double>> expected {
        { "skyCloudBankCount",
            { static_cast<double>(skyClouds::bankCount) } },
        { "skyCloudClumpFrequency", { skyClouds::clumpFrequency } },
        { "skyCloudLobeFrequency", { skyClouds::lobeFrequency } },
        { "skyCloudCrumbFrequency", { skyClouds::crumbFrequency } },
        { "skyCloudLobeAmount", { skyClouds::lobeAmount } },
        { "skyCloudCrumbAmount", { skyClouds::crumbAmount } },
        { "skyCloudTextureAmount", { skyClouds::textureAmount } },
        { "skyCloudRimWarpFrequency", { skyClouds::rimWarpFrequency } },
        { "skyCloudRimWarpAmount", { skyClouds::rimWarpAmount } },
        { "skyCloudErosionAmount", { skyClouds::erosionAmount } },
        { "skyCloudErosionFrequency", { skyClouds::erosionFrequency } },
        { "skyCloudWarpFrequency", { skyClouds::warpFrequency } },
        { "skyCloudWarpStrength", { skyClouds::warpStrength } },
        { "skyCloudEdge", { skyClouds::edge } },
    };
    for (const skyClouds::Bank& bank : skyClouds::banks) {
        expected["skyCloudBankHeight"].push_back(bank.height);
        expected["skyCloudBankScale"].push_back(bank.scale);
        expected["skyCloudBankWind"].push_back(bank.wind.x);
        expected["skyCloudBankWind"].push_back(bank.wind.y);
        expected["skyCloudBankSeed"].push_back(bank.seed.x);
        expected["skyCloudBankSeed"].push_back(bank.seed.y);
        expected["skyCloudBankCoverage"].push_back(bank.coverage);
        expected["skyCloudBankOpacity"].push_back(bank.opacity);
    }

    for (const auto& [name, numbers] : expected) {
        const auto found = glsl.find(name);
        const bool matches =
            found != glsl.end() && sameNumbers(found->second, numbers);
        CHECK(matches);
        if (!matches) {
            std::cerr << "  " << name << " in " << header.string()
                      << (found == glsl.end()
                              ? " is missing"
                              : " differs from engine/render/SkyCloudLayer.hpp")
                      << '\n';
        }
    }
    // And nothing the shader names is missing from the twin.
    for (const auto& [name, numbers] : glsl) {
        const bool known = expected.contains(name);
        CHECK(known);
        if (!known) {
            std::cerr << "  " << name << " in " << header.string()
                      << " has no counterpart here. Add it to"
                         " engine/render/SkyCloudLayer.hpp and to this test.\n";
        }
    }
}

void testABankIsBrokenCloud()
{
    TEST("aBankIsBrokenCloud");
    // Most of a bank is open sky, exactly; some of it is thick cloud; and
    // the cover is never negative and never the whole of what is behind.
    for (const skyClouds::Bank& bank : skyClouds::banks) {
        std::size_t open = 0;
        std::size_t thick = 0;
        constexpr std::size_t samples = 6400;
        for (std::size_t index = 0; index < samples; ++index) {
            const Vec2 world {
                static_cast<float>(index % 80) * 2.9f - 110.0f,
                static_cast<float>(index / 80) * 3.1f - 120.0f,
            };
            const float cover = skyClouds::cover(
                skyClouds::place(bank, world, 12.0f), 12.0f,
                bank.coverage, bank.opacity, 1.0f);
            CHECK(cover >= 0.0f && cover < 1.0f);
            open += cover == 0.0f ? 1 : 0;
            thick += cover > 0.5f ? 1 : 0;
        }
        CHECK(open > samples / 2);
        CHECK(thick > samples / 20);
    }
}

void testNeighbouringPlacesAgree()
{
    TEST("neighbouringPlacesAgree");
    // The cover has no seam along a lattice line: the hash is integers, so
    // neighbouring cells agree on the corners they share. A short step
    // never changes it by much, wherever the step lands.
    const skyClouds::Bank& bank = skyClouds::banks[skyClouds::nearestBank];
    float largest = 0.0f;
    float previous = skyClouds::cover(
        { -9.0f, 3.3f }, 5.0f, bank.coverage, bank.opacity, 1.0f);
    for (int step = 1; step <= 40000; ++step) {
        const Vec2 p {
            -9.0f + static_cast<float>(step) * 0.0005f,
            3.3f + static_cast<float>(step) * 0.00031f,
        };
        const float here =
            skyClouds::cover(p, 5.0f, bank.coverage, bank.opacity, 1.0f);
        largest = std::max(largest, std::abs(here - previous));
        previous = here;
    }
    CHECK(largest < 0.05f);
}

void testABankKeepsItsCloudsAsItDrifts()
{
    TEST("aBankKeepsItsCloudsAsItDrifts");
    // Half a minute on, a cloud is where its bank's drift has carried it,
    // much the shape it was: following the drift finds more of the old sky
    // than standing still does, and far more in the nearest bank, which
    // travels fastest against its own slowly changing outlines. That drift
    // is the motion the cloud light takes on.
    for (const skyClouds::Bank& bank : skyClouds::banks) {
        const Vec2 velocity = skyClouds::drift(bank);
        constexpr float later = 30.0f;
        double followed = 0.0;
        double stood = 0.0;
        for (int index = 0; index < 3000; ++index) {
            const Vec2 world {
                static_cast<float>(index % 60) * 3.7f - 100.0f,
                static_cast<float>(index / 60) * 4.3f - 100.0f,
            };
            const auto coverAt = [&](Vec2 at, float time) {
                return skyClouds::cover(skyClouds::place(bank, at, time),
                    time, bank.coverage, bank.opacity, 1.0f);
            };
            const float before = coverAt(world, 0.0f);
            followed += std::abs(coverAt({ world.x + velocity.x * later,
                world.y + velocity.y * later }, later) - before);
            stood += std::abs(coverAt(world, later) - before);
        }
        CHECK(stood > 0.0);
        CHECK(followed < stood * 0.7);
        if (&bank == &skyClouds::banks[skyClouds::nearestBank]) {
            CHECK(followed < stood * 0.5);
        }
    }
    // The nearest bank's drift is the wind.
    const Vec2 wind = skyClouds::windHeading();
    const Vec2 nearest = skyClouds::drift(skyClouds::banks[skyClouds::nearestBank]);
    CHECK(std::abs(wind.x * wind.x + wind.y * wind.y - 1.0f) < 1.0e-5f);
    CHECK(wind.x * nearest.x + wind.y * nearest.y > 0.0f);
    CHECK(std::abs(wind.x * nearest.y - wind.y * nearest.x) < 1.0e-5f);
}

void testTheOpeningIsWhatTheBanksLeave()
{
    TEST("theOpeningIsWhatTheBanksLeave");
    const Vec3 eye { 6.0f, 17.0f, 23.0f };
    std::size_t open = 0;
    std::size_t clouded = 0;
    for (int index = 0; index < 2500; ++index) {
        Vec3 ray {
            static_cast<float>(index % 50) * 0.03f - 0.75f,
            static_cast<float>(index / 50) * 0.03f - 0.9f,
            -1.0f,
        };
        const float length =
            std::sqrt(ray.x * ray.x + ray.y * ray.y + ray.z * ray.z);
        ray = { ray.x / length, ray.y / length, ray.z / length };
        const float opening = skyClouds::opening(eye, ray, 3.0f, 1.0f);
        CHECK(opening > 0.0f && opening <= 1.0f);
        // Bank by bank, as the sky lays one over the other.
        float expected = 1.0f;
        for (const skyClouds::Bank& bank : skyClouds::banks) {
            const float distance = (bank.height - eye.z) / ray.z;
            expected *= 1.0f - skyClouds::visibility(ray) * skyClouds::cover(
                skyClouds::place(bank,
                    { eye.x + ray.x * distance, eye.y + ray.y * distance },
                    3.0f),
                3.0f, bank.coverage, bank.opacity,
                skyClouds::fineDetail(ray));
        }
        CHECK(std::abs(opening - expected) < 1.0e-5f);
        open += opening == 1.0f ? 1 : 0;
        clouded += opening < 0.6f ? 1 : 0;
    }
    CHECK(open > 250);
    CHECK(clouded > 250);

    // A ray that does not look down sees no bank, and an eye under a bank
    // does not see that bank.
    CHECK(skyClouds::opening(eye, { 0.0f, 1.0f, 0.0f }, 3.0f, 1.0f) == 1.0f);
    CHECK(skyClouds::opening(eye, { 0.0f, 0.6f, 0.8f }, 3.0f, 1.0f) == 1.0f);
    const Vec3 underAll { 0.0f, 0.0f, -200.0f };
    for (int index = 0; index < 50; ++index) {
        const float lean = static_cast<float>(index) * 0.02f - 0.5f;
        const float length = std::sqrt(lean * lean + 1.0f);
        CHECK(skyClouds::opening(underAll,
            { lean / length, 0.0f, -1.0f / length }, 3.0f, 1.0f) == 1.0f);
    }
}

} // namespace

int main()
{
    testTheShaderAndTheTwinShareTheirConstants();
    testABankIsBrokenCloud();
    testNeighbouringPlacesAgree();
    testABankKeepsItsCloudsAsItDrifts();
    testTheOpeningIsWhatTheBanksLeave();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "sky_cloud_layer: " << checks << " checks passed\n";
    return 0;
}
