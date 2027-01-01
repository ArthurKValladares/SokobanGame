// Covers what the CPU works out for a frame's weather: the ground it lands
// on, the clock of its wind, the draws of its particles and its uniform.

#include "TestHarness.hpp"

#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/WeatherLook.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>

namespace {

using namespace sokoban;

bool near(float a, float b, float tolerance = 0.001f) { return std::abs(a - b) <= tolerance; }

RenderFrameData::Tile block(int x, int y, float base, float height)
{
    RenderFrameData::Tile tile;
    tile.position = { static_cast<float>(x), static_cast<float>(y) };
    tile.size = { 1.0f, 1.0f };
    tile.baseElevation = base;
    tile.height = height;
    return tile;
}

// Eight by six cells of ground with a wall of two along one side.
RenderFrameData island(WeatherKind kind)
{
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 8;
    frame.boardHeight = 6;
    frame.boardDepth = 3;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 8; ++x) {
            auto ground = block(x, y, 0.0f, 1.0f);
            ground.groundTop = true;
            frame.tiles.push_back(ground);
        }
    }
    auto wall = block(0, 0, 1.0f, 1.0f);
    wall.groundTop = true;
    frame.tiles.push_back(wall);
    auto rock = block(3, 2, 1.0f, 1.0f);
    rock.interactionOutline = true;
    frame.tiles.push_back(rock);
    frame.lighting.weather.board = BoardWeather::standard(kind);
    return frame;
}

std::unique_ptr<WeatherGround> survey(const RenderFrameData& frame)
{
    auto ground = std::make_unique<WeatherGround>();
    surveyWeatherGround(frame, *ground);
    return ground;
}

void testOnlySomeFramesHaveWeather()
{
    TEST("onlySomeFramesHaveWeather");
    CHECK(!weatherDrawn(RenderFrameData {}));
    auto frame = island(WeatherKind::Rain);
    CHECK(weatherDrawn(frame));
    frame.lighting.weather.strength = 0.0f;
    CHECK(!weatherDrawn(frame));
    frame.lighting.weather.strength = 1.0f;
    frame.viewMode = RenderViewMode::TopDown2D;
    CHECK(!weatherDrawn(frame));
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.lighting.weather.board.reset();
    CHECK(!weatherDrawn(frame));
}

void testEveryKindHasALook()
{
    TEST("everyKindHasALook");
    WeatherParticleDraws storage;
    for (const auto& kind : weatherKinds) {
        const auto frame = island(kind.kind);
        const auto ground = survey(frame);
        const auto draws = weatherParticleDraws(frame, *ground, storage);
        const auto& look = weatherLook(kind.kind);
        CHECK_MESSAGE(look.particlesCount > 0 || look.air.fog > 1.0f, kind.name.data());
        // A splash follows the drops that make it, never leads.
        CHECK(look.particlesCount == 0 || look.particles[0].kind != WeatherParticle::Splash);
        // The shadows lie under everything that flies.
        CHECK(std::ranges::is_partitioned(draws, &WeatherParticleDraw::shadow));
        for (const auto& draw : draws) CHECK(draw.instances <= 12000);
        WeatherClock clock;
        clock.advance(12.0f, *frame.lighting.weather.board);
        const auto uniform = weatherUniform(frame, *ground, clock);
        CHECK(std::isfinite(uniform.media.x) && std::isfinite(uniform.effects.w));
        CHECK(uniform.sunAndExposure.z > 0.0f);
    }
}

void testGroundIsWhereMostOfTheLandIs()
{
    TEST("groundIsWhereMostOfTheLandIs");
    auto frame = island(WeatherKind::Snow);
    auto ground = survey(frame);
    CHECK(ground->ground == 1.0f);
    CHECK(ground->water < -100.0f);
    CHECK((ground->land == Vec4 { 0.0f, 0.0f, 8.0f, 6.0f }));
    CHECK(ground->box.x < 0.0f && ground->box.z > 8.0f);
    CHECK(ground->has(ground->pieces, 3, 2) && !ground->has(ground->pieces, 4, 2));
    CHECK(!ground->has(ground->pieces, -500, 900));
    CHECK(near(ground->heightAt({ 0.5f, 0.5f }), 2.0f));
    CHECK(near(ground->heightAt({ 6.5f, 4.5f }), 1.0f));

    // A wall over most of the board does not hide that it stands on more of
    // the ground than it covers.
    for (int x = 0; x < 6; ++x) {
        for (int y = 0; y < 3; ++y) {
            auto wall = block(x, y, 1.0f, 1.0f);
            wall.groundTop = true;
            frame.tiles.push_back(wall);
        }
    }
    CHECK(survey(frame)->ground == 1.0f);

    // Previews of an edit are not on the board.
    auto preview = block(100, 100, 0.0f, 1.0f);
    preview.groundTop = true;
    preview.isResizePreview = true;
    frame.tiles.push_back(preview);
    CHECK((survey(frame)->land == Vec4 { 0.0f, 0.0f, 8.0f, 6.0f }));
}

void testLargeBoardsStayInTheMap()
{
    TEST("largeBoardsStayInTheMap");
    auto frame = island(WeatherKind::Rain);
    frame.boardWidth = 300;
    frame.boardHeight = 200;
    for (int x = 8; x < 300; ++x) {
        auto far = block(x, x % 200, 0.0f, 1.0f);
        far.groundTop = true;
        far.interactionOutline = true;
        frame.tiles.push_back(far);
    }
    const auto ground = survey(frame);
    CHECK(ground->size <= WeatherGround::side);
    WeatherParticleDraws storage;
    for (const auto& draw : weatherParticleDraws(frame, *ground, storage)) {
        CHECK(draw.instances <= 12000);
    }
}

void testMapLooksStraightDown()
{
    TEST("mapLooksStraightDown");
    const auto frame = island(WeatherKind::Rain);
    const auto ground = survey(frame);
    const auto layout = weatherGroundLayout(frame, *ground);
    const Vec4 corner = IsoScenePreparer::projectShadowPoint(layout,
        { static_cast<float>(ground->origin.x), static_cast<float>(ground->origin.y), 1.0f });
    CHECK(near(corner.x, -1.0f) && near(corner.y, -1.0f));
    // The shader turns the depth back into a height with the uniform's lane.
    const auto uniform = weatherUniform(frame, *ground, {});
    CHECK(near(uniform.mapArea.w * (1.0f - corner.z), 1.0f));
}

void testWindAddsUpAndSurvivesChanges()
{
    TEST("windAddsUpAndSurvivesChanges");
    BoardWeather weather = BoardWeather::standard(WeatherKind::Leaves);
    weather.wind = 0.5f;
    weather.directionDegrees = 0.0f;
    WeatherClock clock;
    clock.advance(10.0f, weather);
    CHECK(near(clock.drift.x, 5.0f) && near(clock.drift.y, 0.0f));
    clock.advance(10.1f, weather);
    CHECK(near(clock.drift.x, 5.05f));
    // Turning the wind bends the path from here on and moves nothing.
    weather.directionDegrees = 90.0f;
    weather.wind = 1.0f;
    clock.advance(10.2f, weather);
    CHECK(near(clock.drift.x, 5.05f) && near(clock.drift.y, 0.1f));
    CHECK(near(clock.gust, 5.15f));
    // Another level's clock, or the same one started over.
    clock.advance(2.0f, weather);
    CHECK(near(clock.drift.y, 2.0f) && near(clock.gust, 2.0f));
    clock.advance(WeatherClock::period * 5.0f + 3.0f, weather);
    CHECK(near(clock.time, 3.0f, 0.01f));
}

void testIntensityAndStrengthScaleTheWeather()
{
    TEST("intensityAndStrengthScaleTheWeather");
    auto frame = island(WeatherKind::Rain);
    const auto ground = survey(frame);
    WeatherParticleDraws storage;
    const auto instances = [&] {
        uint32_t total = 0;
        for (const auto& draw : weatherParticleDraws(frame, *ground, storage)) total += draw.instances;
        return total;
    };
    frame.lighting.weather.board->intensity = 1.0f;
    const auto full = instances();
    const auto thick = weatherUniform(frame, *ground, {});
    frame.lighting.weather.strength = 0.5f;
    const auto half = instances();
    CHECK(half > 0 && std::abs(static_cast<int>(full) - 2 * static_cast<int>(half)) <= 4);
    const auto thin = weatherUniform(frame, *ground, {});
    CHECK(thin.media.x < thick.media.x && thin.surfaces.x < thick.surfaces.x);
    CHECK(thin.tintAndSaturation.x > thick.tintAndSaturation.x);
}

void testQualityDrawsLessOfTheSameWeather()
{
    TEST("qualityDrawsLessOfTheSameWeather");
    WeatherParticleDraws storage;
    auto frame = island(WeatherKind::Fireflies);
    const auto total = [&](bool shadows, bool fireflies = false) {
        const auto ground = survey(frame);
        uint32_t count = 0;
        for (const auto& draw : weatherParticleDraws(frame, *ground, storage)) {
            if (draw.shadow == shadows && (!fireflies || draw.look->kind == WeatherParticle::Firefly)) {
                count += draw.instances;
            }
        }
        return count;
    };
    // Each firefly is also a light, so none of them may go missing.
    const auto fireflies = total(false, true);
    frame.lighting.weather.particleShare = 0.5f;
    CHECK(fireflies > 0 && total(false, true) == fireflies);

    frame = island(WeatherKind::Petals);
    const auto full = total(false);
    frame.lighting.weather.particleShare = 0.5f;
    CHECK(std::abs(static_cast<int>(full) - 2 * static_cast<int>(total(false))) <= 4);
    CHECK(total(true) > 0);
    frame.lighting.weather.particleShadows = false;
    CHECK(total(true) == 0);

    frame.lighting.weather.airSteps = 12;
    const auto ground = survey(frame);
    CHECK(weatherUniform(frame, *ground, {}).timeAndAmount.w == 12.0f);
}

void testFirefliesKeepAboveTheBoard()
{
    TEST("firefliesKeepAboveTheBoard");
    const auto frame = island(WeatherKind::Fireflies);
    const auto ground = survey(frame);
    WeatherClock clock;
    for (int second = 0; second < 40; ++second) {
        clock.advance(static_cast<float>(second), *frame.lighting.weather.board);
        const auto uniform = weatherUniform(frame, *ground, clock);
        const auto count = static_cast<std::size_t>(uniform.lightColorAndCount.w);
        CHECK(count >= 4 && count <= weatherFireflyCapacity);
        for (std::size_t i = 0; i < count; ++i) {
            const Vec4& light = uniform.lights[i];
            CHECK(light.z > ground->heightAt({ light.x, light.y }) || light.z > ground->ground);
            CHECK(light.w >= 0.0f && light.w <= 1.0f);
        }
    }
}

void testNoiseIsCompleteAndRepeatable()
{
    TEST("noiseIsCompleteAndRepeatable");
    const auto noise = weatherNoise();
    CHECK(noise.size() == std::size_t { weatherNoiseSide } * weatherNoiseSide * weatherNoiseSide * 2);
    CHECK(noise == weatherNoise());
    const auto [low, high] = std::ranges::minmax(noise);
    CHECK(std::to_integer<int>(low) < 80 && std::to_integer<int>(high) > 175);
}

} // namespace

int main()
{
    testOnlySomeFramesHaveWeather();
    testEveryKindHasALook();
    testGroundIsWhereMostOfTheLandIs();
    testLargeBoardsStayInTheMap();
    testMapLooksStraightDown();
    testWindAddsUpAndSurvivesChanges();
    testIntensityAndStrengthScaleTheWeather();
    testQualityDrawsLessOfTheSameWeather();
    testFirefliesKeepAboveTheBoard();
    testNoiseIsCompleteAndRepeatable();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "weather_look: " << checks << " checks passed\n";
    return 0;
}
