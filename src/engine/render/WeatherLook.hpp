#pragma once

#include "engine/BoardWeather.hpp"
#include "engine/Math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// What each kind of weather draws, and everything about a frame's weather
// that is worked out on the CPU. The shaders are weather_*.glsl.
//
// Weather stands in the world: it goes behind walls, lies in their shadow,
// lands on what is under it and falls on past the island. Every particle is
// a function of its number and the time, so none is stored.
namespace sokoban {

struct RenderFrameData;
struct ShadowRenderLayout;

// How a kind changes the air and the light on the scene, at full intensity.
// The colors are display colors, as the picture is graded after the tonemap's
// curve; see weather_compose.frag.glsl.
struct WeatherAir {
    Vec3 tint { 1.0f, 1.0f, 1.0f };
    float saturation = 1.0f;
    float contrast = 1.0f;
    Vec3 hazeColor { 1.0f, 1.0f, 1.0f };
    // Fog in the open air around the board, and how much of it lies on the
    // ground as well.
    float fog = 0.0f;
    float fogOnGround = 1.0f;
    // Dust that gusts lift off the ground.
    float dust = 0.0f;
    // Sheets of sand or snow. Airy ones keep above the ground.
    float sheets = 0.0f;
    float sheetsAiry = 0.0f;
    // Light through the gaps between clouds, and how dark it is under them.
    float shafts = 0.0f;
    Vec3 shaftColor { 1.0f, 1.0f, 1.0f };
    float cloudShade = 0.0f;
    float aurora = 0.0f;
    float wet = 0.0f;
    float ripples = 0.0f;
    float heat = 0.0f;
    float rainbow = 0.0f;
    // The glow of lava from below, on what faces sideways.
    float lava = 0.0f;
    float lightning = 0.0f;
    bool fireflies = false;
    Vec3 fireflyColor { 1.0f, 1.0f, 1.0f };
};

// The numbers are the shaders' (weather_particle.vert.glsl).
enum class WeatherParticle : uint32_t {
    Raindrop = 0,
    Flake = 1,
    Leaf = 2,
    Petal = 3,
    // A streak of sand or snow on the wind.
    Grain = 4,
    Ember = 5,
    // Where a raindrop lands. It moves as the entry before it does.
    Splash = 7,
    DandelionSeed = 8,
    DustDevil = 10,
    AshFlake = 11,
    Glint = 12,
    Firefly = 13,
    // Straw and bits of leaf that lie on the ground until a gust takes them.
    Debris = 14,
    Dust = 15,
};

struct WeatherParticles {
    WeatherParticle kind = WeatherParticle::Raindrop;
    // How many there are around an ordinary board at full intensity.
    float count = 0.0f;
    float size = 0.0f;
    float length = 0.0f;
    float alpha = 1.0f;
    // Tiles per second down, and along the wind at its hardest.
    float fall = 0.0f;
    float drift = 0.0f;
    float sway = 0.0f;
    // Seconds it stays where it landed.
    float rest = 0.0f;
    // The heights it is found between, from the ground.
    float top = 5.0f;
    float bottom = 0.0f;
    // How dark its shadow on the ground is; zero for none.
    float shadow = 0.0f;
    // How much of it gives light of its own.
    float glow = 0.0f;
    // Each particle has a color between these.
    Vec3 colorA { 1.0f, 1.0f, 1.0f };
    Vec3 colorB { 1.0f, 1.0f, 1.0f };
};

inline constexpr std::size_t weatherParticlesCapacity = 3;

struct WeatherLook {
    WeatherAir air;
    std::array<WeatherParticles, weatherParticlesCapacity> particles {};
    std::size_t particlesCount = 0;
};

[[nodiscard]] const WeatherLook& weatherLook(WeatherKind kind);

// One instanced draw of particles.
struct WeatherParticleDraw {
    const WeatherParticles* look = nullptr;
    // What it moves like: itself, or for a splash the drops that make it.
    const WeatherParticles* motion = nullptr;
    // Particles that share a seed share their paths.
    float seed = 1.0f;
    uint32_t instances = 0;
    // Six vertices make a quad; a dandelion seed is many of them.
    uint32_t vertices = 6;
    bool shadow = false;
};

inline constexpr std::size_t weatherFireflyCapacity = 24;

// The board as the weather meets it, a value for each cell of a square
// around the part the camera frames. The precise heights are drawn from
// above on the GPU; this is for what needs whole cells.
struct WeatherGround {
    static constexpr int32_t side = 64;
    static constexpr std::size_t cells = static_cast<std::size_t>(side) * side;
    using Bits = std::array<uint32_t, cells / 32>;

    // The square: its corner, and how many cells of it are used.
    GridPosition origin {};
    int32_t size = 0;
    // The height most of the land lies at, and of the water's surface.
    float ground = 1.0f;
    float water = -1000.0f;
    // What stands no lower than the ground, and the part of it in view.
    Vec4 land {};
    Vec4 focus {};
    // Where particles are, which is around the part in view.
    Vec4 box {};
    std::array<float, cells> top {};
    // Cells with a piece of the puzzle on them, and cells of water.
    Bits pieces {};
    Bits waters {};

    [[nodiscard]] std::optional<std::size_t> cellIndex(int32_t x, int32_t y) const
    {
        x -= origin.x;
        y -= origin.y;
        if (x < 0 || y < 0 || x >= size || y >= size) return std::nullopt;
        return static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x);
    }
    [[nodiscard]] bool has(const Bits& bits, int32_t x, int32_t y) const
    {
        const auto index = cellIndex(x, y);
        return index && (bits[*index / 32] >> (*index % 32) & 1U) != 0;
    }
    // Smooth from cell to cell, so that a light that follows it never jumps.
    [[nodiscard]] float heightAt(Vec2 position) const;
};

// How far the wind has carried things. It is added up from frame to frame so
// that a change of the wind never throws what is in the air about. Where the
// clock itself jumps, it starts again from the clock.
struct WeatherClock {
    // Often enough that single precision stays far finer than a pixel.
    static constexpr float period = 3600.0f;

    float time = -1.0f;
    float gust = 0.0f;
    Vec2 drift {};

    void advance(float clockSeconds, const BoardWeather& weather);
};

// The weather in SceneFrameUniform; the lanes are named in SceneFrame.glsl.
struct WeatherUniform {
    Mat4 worldFromClip {};
    Vec4 land {};
    Vec4 focus {};
    Vec4 box {};
    Vec4 mapArea {};
    Vec4 timeAndAmount {};
    Vec4 wind {};
    Vec4 driftAndHeights {};
    Vec4 sunAndExposure {};
    Vec4 sunLightAndCurve {};
    Vec4 ambientAndFlat {};
    Vec4 hazeAndGroundFog {};
    Vec4 shaftAndAiry {};
    Vec4 media {};
    Vec4 surfaces {};
    Vec4 effects {};
    Vec4 tintAndSaturation {};
    Vec4 flashAndContrast {};
    Vec4 lightColorAndCount {};
    Vec4 targetSizes {};
    std::array<Vec4, weatherFireflyCapacity> lights {};
    WeatherGround::Bits pieces {};
    WeatherGround::Bits waters {};
};
static_assert(sizeof(WeatherUniform) == 64 + 19 * 16 + weatherFireflyCapacity * 16 + 2 * 512);

// Whether the frame has weather to draw.
[[nodiscard]] bool weatherDrawn(const RenderFrameData& frame);

// Fills `ground`, which is large enough to be worth keeping.
void surveyWeatherGround(const RenderFrameData& frame, WeatherGround& ground);

// The square seen straight down, as a shadow map sees the board from the sun.
[[nodiscard]] ShadowRenderLayout weatherGroundLayout(
    const RenderFrameData& frame, const WeatherGround& ground);

// All but `worldFromClip` and `targetSizes`, which are the renderer's.
[[nodiscard]] WeatherUniform weatherUniform(
    const RenderFrameData& frame, const WeatherGround& ground, const WeatherClock& clock);

// The frame's draws in their order, shadows first, written to `draws`.
using WeatherParticleDraws = std::array<WeatherParticleDraw, weatherParticlesCapacity * 2>;
[[nodiscard]] std::span<const WeatherParticleDraw> weatherParticleDraws(
    const RenderFrameData& frame, const WeatherGround& ground, WeatherParticleDraws& draws);

// Tiling lumps in a cube for the media, two bytes a texel: soft ones, then
// finer ones. Made once, when the renderer starts.
inline constexpr uint32_t weatherNoiseSide = 48;
[[nodiscard]] std::vector<std::byte> weatherNoise();

} // namespace sokoban
