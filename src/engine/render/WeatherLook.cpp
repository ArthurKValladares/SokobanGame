#include "engine/render/WeatherLook.hpp"

#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/Tonemap.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sokoban {
namespace {

using Particle = WeatherParticle;

// The looks, in the order of WeatherKind. They were tuned against pictures of
// the game's own levels.
constexpr std::array<WeatherLook, weatherKinds.size()> looks { {
    { // Rain
        .air = { .tint = { 0.86f, 0.94f, 0.97f }, .saturation = 0.88f, .hazeColor = { 0.80f, 0.88f, 0.90f },
            .fog = 0.50f, .fogOnGround = 0.45f, .wet = 0.9f, .ripples = 1.0f },
        .particles = { {
            { .kind = Particle::Raindrop, .count = 2300, .size = 0.0120f, .length = 0.62f, .alpha = 0.46f,
                .fall = 9.0f, .drift = 9.0f, .top = 7.0f, .bottom = -9.0f,
                .colorA = { 0.80f, 0.90f, 0.96f }, .colorB = { 0.92f, 0.97f, 1.0f } },
            { .kind = Particle::Splash, .size = 0.075f, .alpha = 0.32f, .colorA = { 0.85f, 0.94f, 1.0f } },
        } },
        .particlesCount = 2,
    },
    { // Storm
        .air = { .tint = { 0.64f, 0.71f, 0.86f }, .saturation = 0.80f, .contrast = 1.05f,
            .hazeColor = { 0.55f, 0.62f, 0.80f }, .fog = 0.60f, .fogOnGround = 0.45f, .cloudShade = 0.25f,
            .wet = 1.0f, .ripples = 1.2f, .lightning = 1.0f },
        .particles = { {
            { .kind = Particle::Raindrop, .count = 3200, .size = 0.0125f, .length = 0.95f, .alpha = 0.48f,
                .fall = 12.0f, .drift = 14.0f, .top = 7.0f, .bottom = -9.0f,
                .colorA = { 0.74f, 0.83f, 0.96f }, .colorB = { 0.90f, 0.95f, 1.0f } },
            { .kind = Particle::Splash, .size = 0.08f, .alpha = 0.32f, .colorA = { 0.80f, 0.90f, 1.0f } },
        } },
        .particlesCount = 2,
    },
    { // SunShower
        .air = { .tint = { 1.03f, 1.01f, 0.92f }, .saturation = 1.06f, .hazeColor = { 0.93f, 0.97f, 0.86f },
            .fog = 0.10f, .shafts = 1.15f, .shaftColor = { 1.0f, 0.90f, 0.62f }, .cloudShade = 0.30f,
            .wet = 0.6f, .ripples = 0.8f, .rainbow = 1.0f },
        .particles = { {
            { .kind = Particle::Raindrop, .count = 1400, .size = 0.0115f, .length = 0.5f, .alpha = 0.62f,
                .fall = 7.0f, .drift = 7.0f, .top = 6.0f, .bottom = -8.0f,
                .colorA = { 1.0f, 0.95f, 0.74f }, .colorB = { 1.0f, 1.0f, 0.93f } },
            { .kind = Particle::Splash, .size = 0.07f, .alpha = 0.36f, .colorA = { 1.0f, 0.98f, 0.85f } },
        } },
        .particlesCount = 2,
    },
    { // Snow
        .air = { .tint = { 0.96f, 0.985f, 1.03f }, .saturation = 0.95f, .hazeColor = { 0.94f, 0.97f, 1.05f },
            .fog = 0.45f, .fogOnGround = 0.0f },
        .particles = { {
            { .kind = Particle::Flake, .count = 2300, .size = 0.042f, .alpha = 0.95f, .fall = 0.85f,
                .drift = 2.2f, .sway = 0.26f, .rest = 0.5f, .top = 7.0f, .bottom = -9.0f, .shadow = 0.42f,
                .colorA = { 0.90f, 0.95f, 1.0f } },
        } },
        .particlesCount = 1,
    },
    { // Blizzard
        .air = { .tint = { 0.90f, 0.96f, 1.05f }, .saturation = 0.78f, .hazeColor = { 1.0f, 1.03f, 1.1f },
            .fog = 0.3f, .fogOnGround = 0.0f, .sheets = 1.0f, .sheetsAiry = 1.0f },
        .particles = { {
            { .kind = Particle::Grain, .count = 1700, .size = 0.017f, .length = 0.30f, .alpha = 0.85f,
                .fall = 1.2f, .drift = 9.0f, .sway = 0.1f, .top = 5.0f, .bottom = -5.0f,
                .colorA = { 0.92f, 0.96f, 1.0f } },
            { .kind = Particle::Flake, .count = 1500, .size = 0.040f, .alpha = 0.9f, .fall = 1.9f,
                .drift = 7.0f, .sway = 0.2f, .rest = 0.3f, .top = 6.0f, .bottom = -7.0f, .shadow = 0.3f,
                .colorA = { 0.95f, 0.98f, 1.0f } },
        } },
        .particlesCount = 2,
    },
    { // Aurora
        .air = { .tint = { 0.96f, 1.0f, 1.04f }, .hazeColor = { 0.6f, 0.8f, 1.0f }, .fog = 0.05f,
            .aurora = 1.0f },
        .particles = { {
            { .kind = Particle::Glint, .count = 130, .size = 0.028f, .alpha = 0.6f, .fall = 0.08f,
                .drift = 0.5f, .sway = 0.15f, .top = 3.0f, .bottom = 0.1f, .glow = 0.5f,
                .colorA = { 0.75f, 1.0f, 0.95f } },
            { .kind = Particle::Flake, .count = 240, .size = 0.020f, .alpha = 0.55f, .fall = 0.30f,
                .drift = 0.8f, .sway = 0.2f, .rest = 0.3f, .top = 4.0f, .bottom = -1.0f,
                .colorA = { 0.80f, 0.95f, 1.0f } },
        } },
        .particlesCount = 2,
    },
    { // Leaves
        .air = { .tint = { 1.05f, 1.0f, 0.91f }, .saturation = 1.04f, .hazeColor = { 1.0f, 0.92f, 0.78f },
            .fog = 0.10f, .cloudShade = 0.30f },
        .particles = { {
            { .kind = Particle::Leaf, .count = 210, .size = 0.17f, .fall = 0.85f, .drift = 4.0f,
                .sway = 0.42f, .rest = 4.0f, .top = 6.0f, .bottom = -7.0f, .shadow = 0.62f,
                .colorA = { 0.86f, 0.36f, 0.12f }, .colorB = { 0.96f, 0.74f, 0.22f } },
            { .kind = Particle::Leaf, .count = 80, .size = 0.14f, .fall = 0.75f, .drift = 4.5f,
                .sway = 0.4f, .rest = 4.0f, .top = 6.0f, .bottom = -7.0f, .shadow = 0.62f,
                .colorA = { 0.62f, 0.20f, 0.12f }, .colorB = { 0.72f, 0.60f, 0.20f } },
        } },
        .particlesCount = 2,
    },
    { // Petals
        .air = { .tint = { 1.02f, 1.0f, 1.0f }, .saturation = 1.03f, .hazeColor = { 1.0f, 0.95f, 0.97f },
            .fog = 0.05f, .cloudShade = 0.16f },
        .particles = { {
            { .kind = Particle::Petal, .count = 420, .size = 0.105f, .fall = 0.62f, .drift = 3.0f,
                .sway = 0.40f, .rest = 4.0f, .top = 6.0f, .bottom = -8.0f, .shadow = 0.55f,
                .colorA = { 0.98f, 0.66f, 0.76f }, .colorB = { 1.0f, 0.90f, 0.94f } },
        } },
        .particlesCount = 1,
    },
    { // Gusts
        .air = { .tint = { 1.01f, 1.005f, 0.97f }, .hazeColor = { 1.12f, 1.01f, 0.82f }, .dust = 2.7f,
            .cloudShade = 0.24f },
        .particles = { {
            { .kind = Particle::Debris, .count = 370, .size = 0.115f, .drift = 2.1f, .shadow = 0.34f },
            { .kind = Particle::Dust, .count = 900, .size = 0.017f, .alpha = 0.75f, .fall = -0.05f,
                .drift = 3.4f, .sway = 0.22f, .top = 1.5f, .bottom = -0.1f,
                .colorA = { 0.86f, 0.72f, 0.48f }, .colorB = { 1.0f, 0.92f, 0.74f } },
            { .kind = Particle::DandelionSeed, .count = 26, .size = 0.085f, .alpha = 0.85f, .fall = 0.03f,
                .drift = 2.6f, .sway = 0.4f, .top = 2.6f, .bottom = 0.1f, .shadow = 0.22f,
                .colorA = { 1.0f, 0.98f, 0.92f } },
        } },
        .particlesCount = 3,
    },
    { // Sandstorm
        .air = { .tint = { 1.03f, 0.95f, 0.82f }, .saturation = 0.92f, .hazeColor = { 0.90f, 0.725f, 0.475f },
            .sheets = 1.25f },
        .particles = { {
            { .kind = Particle::Grain, .count = 2100, .size = 0.011f, .length = 0.36f, .alpha = 0.75f,
                .fall = 0.3f, .drift = 10.0f, .sway = 0.12f, .top = 4.0f, .bottom = -4.0f,
                .colorA = { 0.70f, 0.46f, 0.24f }, .colorB = { 1.0f, 0.88f, 0.64f } },
        } },
        .particlesCount = 1,
    },
    { // Heat
        .air = { .tint = { 1.05f, 1.01f, 0.90f }, .saturation = 1.04f, .contrast = 1.03f,
            .hazeColor = { 1.0f, 0.86f, 0.62f }, .fog = 0.10f, .shafts = 0.35f,
            .shaftColor = { 1.0f, 0.85f, 0.55f }, .heat = 1.0f },
        .particles = { {
            { .kind = Particle::DustDevil, .count = 2000, .size = 0.060f, .alpha = 0.60f, .shadow = 0.10f,
                .colorA = { 0.80f, 0.56f, 0.32f }, .colorB = { 1.0f, 0.84f, 0.60f } },
            { .kind = Particle::Ember, .count = 70, .size = 0.045f, .alpha = 0.35f, .fall = -0.15f,
                .drift = 0.8f, .sway = 0.3f, .top = 3.0f, .bottom = 0.0f, .glow = 0.3f,
                .colorA = { 1.0f, 0.90f, 0.65f }, .colorB = { 1.0f, 1.0f, 0.85f } },
        } },
        .particlesCount = 2,
    },
    { // Ash
        .air = { .tint = { 0.95f, 0.90f, 0.90f }, .saturation = 0.94f, .hazeColor = { 0.62f, 0.36f, 0.30f },
            .fog = 0.42f, .lava = 0.9f },
        .particles = { {
            { .kind = Particle::AshFlake, .count = 900, .size = 0.052f, .alpha = 0.95f, .fall = 0.70f,
                .drift = 2.4f, .sway = 0.30f, .rest = 2.5f, .top = 6.0f, .bottom = -7.0f, .shadow = 0.35f,
                .colorA = { 0.42f, 0.37f, 0.37f }, .colorB = { 0.76f, 0.69f, 0.67f } },
            { .kind = Particle::Ember, .count = 230, .size = 0.13f, .fall = -0.85f, .drift = 2.0f,
                .sway = 0.4f, .top = 4.5f, .bottom = -5.0f, .glow = 0.9f,
                .colorA = { 1.0f, 0.36f, 0.06f }, .colorB = { 1.0f, 0.68f, 0.20f } },
        } },
        .particlesCount = 2,
    },
    { // Fog
        .air = { .tint = { 0.95f, 0.99f, 1.02f }, .saturation = 0.85f, .hazeColor = { 1.02f, 1.07f, 1.12f },
            .fog = 1.9f, .shafts = 0.25f, .shaftColor = { 0.8f, 0.9f, 1.0f } },
    },
    { // Fireflies
        .air = { .tint = { 0.52f, 0.53f, 0.76f }, .saturation = 0.92f, .hazeColor = { 0.48f, 0.45f, 0.72f },
            .fog = 0.30f, .fireflies = true, .fireflyColor = { 1.0f, 0.86f, 0.36f } },
        .particles = { {
            { .kind = Particle::Firefly, .size = 0.17f, .glow = 0.85f,
                .colorA = { 0.92f, 1.0f, 0.42f }, .colorB = { 1.0f, 0.88f, 0.42f } },
            { .kind = Particle::Glint, .count = 120, .size = 0.018f, .alpha = 0.5f, .fall = -0.05f,
                .drift = 0.3f, .sway = 0.35f, .top = 3.0f, .bottom = 0.0f,
                .colorA = { 0.8f, 0.9f, 0.7f }, .colorB = { 1.0f, 1.0f, 0.9f } },
        } },
        .particlesCount = 2,
    },
    { // SunBreaks
        .air = { .tint = { 1.02f, 1.0f, 0.96f }, .hazeColor = { 1.0f, 0.96f, 0.86f }, .fog = 0.03f,
            .shafts = 2.0f, .shaftColor = { 1.0f, 0.90f, 0.66f }, .cloudShade = 0.62f },
        .particles = { {
            { .kind = Particle::DandelionSeed, .count = 22, .size = 0.080f, .alpha = 0.75f, .fall = 0.03f,
                .drift = 1.5f, .sway = 0.45f, .top = 3.2f, .bottom = 0.1f, .shadow = 0.2f,
                .colorA = { 1.0f, 1.0f, 0.95f } },
            { .kind = Particle::Glint, .count = 220, .size = 0.020f, .alpha = 0.9f, .fall = -0.02f,
                .drift = 0.6f, .sway = 0.35f, .top = 3.5f, .bottom = -1.0f, .glow = 0.4f,
                .colorA = { 1.0f, 0.93f, 0.60f }, .colorB = { 1.0f, 1.0f, 0.85f } },
        } },
        .particlesCount = 2,
    },
} };

// How far particles are found past the board, and past what the camera frames.
constexpr float particleReach = 4.5f;
constexpr float particleViewReach = 9.0f;
// A view that travels keeps one size of box, so that what is in the air stays
// where it is while the box slides along.
constexpr float roamingBoxSide = 34.0f;
// The area the counts in the table are for, and the most of one kind.
constexpr float ordinaryArea = 290.0f;
constexpr float maximumInstances = 12000.0f;

struct Bounds {
    Vec2 minimum { 1.0e6f, 1.0e6f };
    Vec2 maximum { -1.0e6f, -1.0e6f };

    void add(Vec2 position, Vec2 size)
    {
        minimum = { std::min(minimum.x, position.x), std::min(minimum.y, position.y) };
        maximum = { std::max(maximum.x, position.x + size.x), std::max(maximum.y, position.y + size.y) };
    }
    [[nodiscard]] bool empty() const { return minimum.x >= maximum.x || minimum.y >= maximum.y; }
    [[nodiscard]] Vec4 lanes() const { return { minimum.x, minimum.y, maximum.x, maximum.y }; }
};

// The part of `a` inside `b`, or `b` where they do not meet.
[[nodiscard]] Bounds common(const Bounds& a, const Bounds& b)
{
    const Bounds result {
        .minimum = { std::max(a.minimum.x, b.minimum.x), std::max(a.minimum.y, b.minimum.y) },
        .maximum = { std::min(a.maximum.x, b.maximum.x), std::min(a.maximum.y, b.maximum.y) },
    };
    return result.empty() ? b : result;
}

[[nodiscard]] Bounds grown(const Bounds& bounds, float by)
{
    return { .minimum = bounds.minimum - Vec2 { by, by }, .maximum = bounds.maximum + Vec2 { by, by } };
}

[[nodiscard]] bool authored(const auto& surface) { return !surface.isEditorPreview && !surface.isResizePreview; }

[[nodiscard]] bool isLand(const RenderFrameData::Tile& tile)
{
    return authored(tile) && !tile.pickOnly && (tile.groundTop || tile.groundBody || tile.groundModule);
}

[[nodiscard]] float topOf(const RenderFrameData::Tile& tile) { return tile.baseElevation + tile.height; }

// The cell a tile stands on, also while it moves.
[[nodiscard]] GridPosition cellOf(const RenderFrameData::Tile& tile)
{
    return { static_cast<int>(std::floor(tile.position.x + tile.size.x * 0.5f)),
        static_cast<int>(std::floor(tile.position.y + tile.size.y * 0.5f)) };
}

[[nodiscard]] float hash(float n)
{
    const float value = std::sin(n * 127.1f + 11.7f) * 43758.5453f;
    return value - std::floor(value);
}

[[nodiscard]] float amountOf(const RenderFrameData& frame)
{
    const auto& weather = frame.lighting.weather;
    return weather.board->intensity * std::clamp(weather.strength, 0.0f, 1.0f);
}

// One at full intensity. It rises quickly at first, so that a weak weather is
// still there.
[[nodiscard]] float effectOf(float amount) { return std::pow(amount * 2.0f, 0.8f) * 0.574f; }

// Two strokes of lightning, the second soon after the first, every 9 seconds.
constexpr float lightningPeriod = 9.0f;
[[nodiscard]] float lightningAt(float time)
{
    const auto stroke = [](float since) {
        return since < 0.0f ? 0.0f : std::min(1.0f, since / 0.16f) * std::exp(-since * 2.0f);
    };
    const float since = std::fmod(time, lightningPeriod);
    return stroke(since - 1.0f) * 0.75f + stroke(since - 1.8f);
}

[[nodiscard]] std::size_t fireflyCount(float amount)
{
    return std::min(weatherFireflyCapacity,
        static_cast<std::size_t>(std::lround(4.0f + 20.0f * amount)));
}

// Wandering lights that keep a little above whatever is under them.
[[nodiscard]] Vec4 fireflyAt(std::size_t number, float time, float amount, const WeatherGround& ground)
{
    const float i = static_cast<float>(number);
    const float a = hash(i + 0.2f) * 40.0f;
    const float b = hash(i + 0.5f);
    const float c = hash(i + 0.8f);
    const float t = time * (0.10f + 0.10f * c);
    const Vec4& area = ground.focus;
    const Vec2 position {
        area.x - 0.6f + (area.z - area.x + 1.2f) * (0.5f + 0.5f * std::sin(t + a) * (0.55f + 0.45f * b)),
        area.y - 0.4f + (area.w - area.y + 0.8f) * (0.5f + 0.5f * std::cos(t * 0.83f + b * 40.0f)),
    };
    const float blink = std::pow(0.5f + 0.5f * std::sin(time * (0.5f + 0.4f * c) + b * 40.0f), 1.1f);
    return {
        position.x,
        position.y,
        std::max(ground.heightAt(position), ground.ground) + 0.35f + 0.5f * c +
            0.15f * std::sin(time * 1.3f + i),
        (0.2f + 0.8f * blink) * std::min(1.0f, amount * 4.0f),
    };
}

// The height most of the land lies at. Land carries land, so what counts is
// how much more of it there is at a height than right above it.
[[nodiscard]] float commonGround(const RenderFrameData& frame, const Bounds& within)
{
    constexpr int highest = 32;
    std::array<float, highest + 2> area {};
    const auto add = [&](Vec2 position, Vec2 size, float height) {
        const Vec2 middle = position + size * 0.5f;
        if (middle.x < within.minimum.x || middle.x > within.maximum.x ||
            middle.y < within.minimum.y || middle.y > within.maximum.y) return;
        area[static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(height)), 0, highest))] +=
            size.x * size.y;
    };
    for (const auto& tile : frame.tiles) {
        if (isLand(tile)) add(tile.position, tile.size, topOf(tile));
    }
    for (const auto& water : frame.waterSurfaces) {
        if (authored(water)) add(water.position, water.size, water.elevation);
    }
    std::size_t best = 1;
    float most = 0.0f;
    for (std::size_t height = 0; height + 1 < area.size(); ++height) {
        const float open = area[height] - area[height + 1];
        if (open > most) {
            most = open;
            best = height;
        }
    }
    return static_cast<float>(best);
}

} // namespace

const WeatherLook& weatherLook(WeatherKind kind)
{
    return looks[static_cast<std::size_t>(kind)];
}

float WeatherGround::heightAt(Vec2 position) const
{
    // The height of a corner is that of the highest cell around it.
    const auto corner = [&](int32_t x, int32_t y) {
        float highest = 0.0f;
        for (int32_t cy = y - 1; cy <= y; ++cy) {
            for (int32_t cx = x - 1; cx <= x; ++cx) {
                if (const auto index = cellIndex(cx, cy)) highest = std::max(highest, top[*index]);
            }
        }
        return highest;
    };
    const float left = std::floor(position.x);
    const float up = std::floor(position.y);
    const auto x = static_cast<int32_t>(left);
    const auto y = static_cast<int32_t>(up);
    return lerp(lerp(corner(x, y), corner(x + 1, y), position.x - left),
        lerp(corner(x, y + 1), corner(x + 1, y + 1), position.x - left), position.y - up);
}

void WeatherClock::advance(float clockSeconds, const BoardWeather& weather)
{
    const float now = std::fmod(std::max(clockSeconds, 0.0f), period);
    const float radians = weather.directionDegrees * std::numbers::pi_v<float> / 180.0f;
    const Vec2 direction { std::cos(radians), std::sin(radians) };
    const float step = now - time;
    // Longer than any frame that is worth joining to the last.
    constexpr float longestStep = 0.5f;
    if (time < 0.0f || step < 0.0f || step > longestStep) {
        gust = now * weather.wind;
        drift = direction * gust;
    } else {
        gust += step * weather.wind;
        drift = drift + direction * (step * weather.wind);
    }
    time = now;
}

bool weatherDrawn(const RenderFrameData& frame)
{
    const auto& weather = frame.lighting.weather;
    return weather.board && weather.board->intensity > 0.0f && weather.strength > 0.0f &&
        frame.viewMode == RenderViewMode::Isometric3D && frame.boardWidth > 0 && frame.boardHeight > 0 &&
        // Its debug views show raw numbers.
        frame.lighting.ambientOcclusion.debug ==
            RenderFrameData::Lighting::AmbientOcclusion::Debug::Off;
}

void surveyWeatherGround(const RenderFrameData& frame, WeatherGround& ground)
{
    const FramedBoardArea framed = framedBoardArea(frame);
    const Bounds view { .minimum = framed.minimum, .maximum = framed.maximum };
    ground.ground = commonGround(frame, grown(view, 1.0f));

    Bounds land;
    for (const auto& tile : frame.tiles) {
        if (isLand(tile) && topOf(tile) > ground.ground - 0.1f) land.add(tile.position, tile.size);
    }
    for (const auto& water : frame.waterSurfaces) {
        if (authored(water) && water.elevation > ground.ground - 0.6f) land.add(water.position, water.size);
    }
    if (land.empty()) land = view;
    const Bounds focus = common(land, view);
    ground.land = land.lanes();
    ground.focus = focus.lanes();

    const Vec2 middle = (view.minimum + view.maximum) * 0.5f;
    const Bounds box = frame.lighting.weather.roaming
        ? grown({ .minimum = middle, .maximum = middle }, roamingBoxSide * 0.5f)
        : common(grown(land, particleReach), grown(view, particleViewReach));
    ground.box = box.lanes();

    // The square covers the box, a whole number of cells.
    const Bounds covered = common(grown(land, 2.0f), box);
    const Vec2 extent = covered.maximum - covered.minimum;
    ground.size = std::clamp(
        static_cast<int32_t>(std::ceil(std::max(extent.x, extent.y))) + 1, 8, WeatherGround::side);
    const Vec2 center = (covered.minimum + covered.maximum) * 0.5f;
    ground.origin = {
        static_cast<int>(std::floor(center.x - static_cast<float>(ground.size) * 0.5f)),
        static_cast<int>(std::floor(center.y - static_cast<float>(ground.size) * 0.5f)),
    };

    ground.top.fill(0.0f);
    ground.pieces.fill(0U);
    ground.waters.fill(0U);
    const auto mark = [](WeatherGround::Bits& bits, std::size_t index) {
        bits[index / 32] |= 1U << (index % 32);
    };
    for (const auto& tile : frame.tiles) {
        if (!authored(tile) || tile.pickOnly) continue;
        const GridPosition cell = cellOf(tile);
        const auto index = ground.cellIndex(cell.x, cell.y);
        if (!index) continue;
        // Scenery can be far larger than its cell and is no guide to it.
        if (!tile.modelTransform) ground.top[*index] = std::max(ground.top[*index], topOf(tile));
        if (tile.interactionOutline || tile.isPrimaryPlayer) mark(ground.pieces, *index);
    }
    float deepest = -1000.0f;
    for (const auto& water : frame.waterSurfaces) {
        if (!authored(water)) continue;
        const auto index = ground.cellIndex(water.cell.x, water.cell.y);
        if (!index) continue;
        mark(ground.waters, *index);
        ground.top[*index] = std::max(ground.top[*index], water.elevation);
        deepest = std::max(deepest, water.elevation);
    }
    ground.water = deepest;
}

ShadowRenderLayout weatherGroundLayout(const RenderFrameData& frame, const WeatherGround& ground)
{
    const float half = static_cast<float>(ground.size) * 0.5f;
    const Vec2 center = toVec2(ground.origin) + Vec2 { half, half };
    // From above the tallest scenery down to where a level begins.
    const float height = static_cast<float>(frame.boardDepth) + 8.0f;
    return {
        .lightRight = { 1.0f, 0.0f, 0.0f },
        .lightUp = { 0.0f, 1.0f, 0.0f },
        .lightForward = { 0.0f, 0.0f, -1.0f },
        .center = { center.x, center.y, 0.0f },
        .halfWidth = half,
        .halfHeight = half,
        .nearestDepth = -height,
        .farthestDepth = 0.0f,
    };
}

WeatherUniform weatherUniform(
    const RenderFrameData& frame, const WeatherGround& ground, const WeatherClock& clock)
{
    const BoardWeather& weather = *frame.lighting.weather.board;
    const WeatherAir& air = weatherLook(weather.kind).air;
    const float amount = amountOf(frame);
    const float effect = effectOf(amount);
    const float shift = std::min(1.0f, effect * 1.2f);
    const auto graded = [&](float full) { return 1.0f + (full - 1.0f) * shift; };
    const float radians = weather.directionDegrees * std::numbers::pi_v<float> / 180.0f;
    const auto& lighting = frame.lighting;
    const Vec3 sun = normalize(lighting.sun.direction);
    const Vec4& focus = ground.focus;
    const float bolt = std::floor(clock.time / lightningPeriod);
    const auto cells = static_cast<float>(ground.size);

    WeatherUniform uniform {
        .land = ground.land,
        .focus = focus,
        .box = { ground.box.x, ground.box.y, ground.box.z - ground.box.x, ground.box.w - ground.box.y },
        .mapArea = { static_cast<float>(ground.origin.x), static_cast<float>(ground.origin.y), cells,
            static_cast<float>(frame.boardDepth) + 8.0f },
        .timeAndAmount = { clock.time, amount, weather.clear,
            static_cast<float>(lighting.weather.airSteps) },
        .wind = { std::cos(radians), std::sin(radians), weather.wind, clock.gust },
        .driftAndHeights = { clock.drift.x, clock.drift.y, ground.ground, ground.water },
        .sunAndExposure = toVec4(sun.z > 0.05f ? sun : normalize(Vec3 { sun.x, sun.y, 0.05f }),
            exposureMultiplier(frame.outputTransform.exposureEv)),
        .sunLightAndCurve = toVec4(lighting.sun.color * lighting.sun.intensity,
            frame.outputTransform.curve == TonemapCurve::PbrNeutral ? 1.0f : 0.0f),
        .ambientAndFlat = toVec4(lighting.ambient.color * lighting.ambient.intensity,
            frame.flatBackground ? 1.0f : 0.0f),
        .hazeAndGroundFog = toVec4(air.hazeColor, air.fogOnGround),
        .shaftAndAiry = toVec4(air.shaftColor, air.sheetsAiry),
        .media = { air.fog * effect, air.dust * effect, air.sheets * effect, air.shafts * effect },
        .surfaces = { air.wet * effect, air.ripples * effect, air.lava * effect, air.cloudShade * effect },
        .effects = { air.aurora * effect, air.heat * effect, air.rainbow * effect,
            air.lightning * effect * lightningAt(clock.time) },
        .tintAndSaturation = { graded(air.tint.x), graded(air.tint.y), graded(air.tint.z),
            graded(air.saturation) },
        .flashAndContrast = {
            (focus.x + focus.z) * 0.5f + (hash(bolt * 3.1f) - 0.5f) * (focus.z - focus.x + 5.0f),
            hash(bolt * 5.3f) < 0.5f ? focus.y - 2.5f : focus.w + 2.5f,
            ground.ground - 2.6f,
            graded(air.contrast),
        },
        .lightColorAndCount = toVec4(air.fireflyColor, 0.0f),
        .pieces = ground.pieces,
        .waters = ground.waters,
    };
    if (air.fireflies) {
        const std::size_t count = fireflyCount(amount);
        for (std::size_t i = 0; i < count; ++i) {
            uniform.lights[i] = fireflyAt(i, clock.time, amount, ground);
        }
        uniform.lightColorAndCount.w = static_cast<float>(count);
    }
    return uniform;
}

std::span<const WeatherParticleDraw> weatherParticleDraws(
    const RenderFrameData& frame, const WeatherGround& ground, WeatherParticleDraws& draws)
{
    const WeatherLook& look = weatherLook(frame.lighting.weather.board->kind);
    const float amount = amountOf(frame);
    const float area = (ground.box.z - ground.box.x) * (ground.box.w - ground.box.y) / ordinaryArea;
    std::size_t count = 0;
    const auto& quality = frame.lighting.weather;
    for (const bool shadow : { true, false }) {
        if (shadow && !quality.particleShadows) continue;
        for (std::size_t i = 0; i < look.particlesCount; ++i) {
            const WeatherParticles& particles = look.particles[i];
            if (shadow && particles.shadow <= 0.0f) continue;
            const std::size_t source = particles.kind == WeatherParticle::Splash ? i - 1 : i;
            const WeatherParticles& motion = look.particles[source];
            const bool seed = particles.kind == WeatherParticle::DandelionSeed;
            const float wanted = particles.kind == WeatherParticle::Firefly
                ? static_cast<float>(fireflyCount(amount))
                : particles.kind == WeatherParticle::DustDevil ? motion.count * amount
                : motion.count * amount * area * quality.particleShare;
            draws[count++] = {
                .look = &particles,
                .motion = &motion,
                .seed = static_cast<float>(source + 1),
                .instances = static_cast<uint32_t>(std::lround(std::min(wanted, maximumInstances))),
                .vertices = seed && !shadow ? 126U : 6U,
                .shadow = shadow,
            };
        }
    }
    return std::span(draws).first(count);
}

std::vector<std::byte> weatherNoise()
{
    constexpr std::size_t side = weatherNoiseSide;
    constexpr std::size_t texels = side * side * side;
    // Minimal standard generator: the same lumps on every machine.
    uint64_t state = 7;
    const auto random = [&] {
        state = state * 16807U % 2147483647U;
        return static_cast<float>(static_cast<double>(state) / 2147483647.0);
    };
    std::vector<float> soft(texels, 0.0f);
    std::vector<float> fine(texels, 0.0f);
    struct Octave {
        std::size_t cells;
        float soft;
        float fine;
    };
    std::vector<float> lattice;
    for (const Octave octave : { Octave { 4, 0.50f, 0.0f }, Octave { 8, 0.32f, 0.40f },
             Octave { 16, 0.18f, 0.35f }, Octave { 24, 0.0f, 0.25f } }) {
        const std::size_t cells = octave.cells;
        lattice.resize(cells * cells * cells);
        std::ranges::generate(lattice, random);
        struct Place {
            std::size_t low;
            std::size_t high;
            float blend;
        };
        std::array<Place, side> places {};
        for (std::size_t i = 0; i < side; ++i) {
            const float at = static_cast<float>(i * cells) / static_cast<float>(side);
            const auto low = static_cast<std::size_t>(at);
            const float part = at - static_cast<float>(low);
            places[i] = { low, (low + 1) % cells, part * part * (3.0f - 2.0f * part) };
        }
        std::size_t texel = 0;
        for (const Place& z : places) {
            for (const Place& y : places) {
                const float* const rows[] {
                    &lattice[(z.low * cells + y.low) * cells], &lattice[(z.low * cells + y.high) * cells],
                    &lattice[(z.high * cells + y.low) * cells], &lattice[(z.high * cells + y.high) * cells],
                };
                for (const Place& x : places) {
                    const auto across = [&](const float* row) { return lerp(row[x.low], row[x.high], x.blend); };
                    const float value = lerp(lerp(across(rows[0]), across(rows[1]), y.blend),
                        lerp(across(rows[2]), across(rows[3]), y.blend), z.blend);
                    soft[texel] += value * octave.soft;
                    fine[texel] += value * octave.fine;
                    ++texel;
                }
            }
        }
    }
    std::vector<std::byte> result(texels * 2);
    for (std::size_t texel = 0; texel < texels; ++texel) {
        result[texel * 2] = static_cast<std::byte>(static_cast<int>(soft[texel] * 255.0f));
        result[texel * 2 + 1] = static_cast<std::byte>(static_cast<int>(fine[texel] * 255.0f));
    }
    return result;
}

} // namespace sokoban
