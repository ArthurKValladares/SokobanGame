#pragma once

#include "engine/Math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

// The CPU twin of shaders/include/SkyCloudLayer.glsl: the sky's three cloud
// banks as a function of a place and the time, for what has to know on the
// CPU where the clouds stand, which is where the sun falls. The values come
// without the slopes and the clump height the shader also returns, which
// only its lighting and the air's shafts need.
//
// The named constants are the shader's, and sky_cloud_layer reads them out
// of the shader's text to hold the two together. The arithmetic is the
// shader's too, line for line: the hash is the same integers, the rest
// agrees to rounding, and the cloud_light regression compares the two
// through a rendered frame. Change one and change the other.
namespace sokoban::skyClouds {

// One bank: its plane's world Z, its places per world unit, how far its
// places travel in a second, where its pattern starts, the density a place
// needs to hold cloud, and how thick the cloud then is.
struct Bank {
    float height = 0.0f;
    float scale = 1.0f;
    Vec2 wind {};
    Vec2 seed {};
    float coverage = 0.0f;
    float opacity = 0.0f;
};

// From the farthest to the nearest, as the shader's skyCloudBank arrays.
inline constexpr std::size_t bankCount = 3;
inline constexpr std::array<Bank, bankCount> banks { {
    { -90.0f, 0.052f, { 0.004f, -0.002f }, { 38.1f, 7.4f }, 0.38f, 1.0f },
    { -52.0f, 0.084f, { 0.007f, 0.003f }, { -19.3f, 31.8f }, 0.40f, 1.55f },
    { -26.0f, 0.115f, { 0.011f, -0.004f }, { 4.7f, -23.6f }, 0.42f, 2.0f },
} };
// The one under the island, whose drift the wind takes its heading from.
inline constexpr std::size_t nearestBank = bankCount - 1;

inline constexpr float clumpFrequency = 0.50f;
inline constexpr float lobeFrequency = 1.40f;
inline constexpr float crumbFrequency = 3.40f;
inline constexpr float lobeAmount = 0.42f;
inline constexpr float crumbAmount = 0.11f;
inline constexpr float textureAmount = 0.14f;
inline constexpr float rimWarpFrequency = 1.8f;
inline constexpr float rimWarpAmount = 0.14f;
inline constexpr float erosionAmount = 0.32f;
inline constexpr float erosionFrequency = 4.8f;
inline constexpr float warpFrequency = 0.18f;
inline constexpr float warpStrength = 1.2f;
inline constexpr float edge = 0.20f;

// How fast a bank's clouds cross the world, in world units a second. A
// place holds still in the bank while the bank's origin slides under it,
// so the clouds travel against `wind`.
[[nodiscard]] constexpr Vec2 drift(const Bank& bank)
{
    return { -bank.wind.x / bank.scale, -bank.wind.y / bank.scale };
}

// Which way the wind blows, as a unit vector: the heading of the nearest
// bank's drift, for whatever else the same wind moves.
[[nodiscard]] inline Vec2 windHeading()
{
    const Vec2 velocity = drift(banks[nearestBank]);
    const float speed =
        std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    return speed > 0.0f
        ? Vec2 { velocity.x / speed, velocity.y / speed }
        : Vec2 { 1.0f, 0.0f };
}

namespace detail {

[[nodiscard]] constexpr float mix(float from, float to, float amount)
{
    return from + (to - from) * amount;
}

// A puff's radius depends on one byte of its lattice hash. Use the
// shader's arithmetic once for each possible byte.
[[nodiscard]] constexpr auto puffRadiusSquares(float minRadius, float maxRadius, float smallBias)
{
    std::array<float, 256> squares {};
    for (std::size_t i = 0; i < squares.size(); ++i) {
        float size = static_cast<float>(i) * (1.0f / 255.0f);
        size *= mix(1.0f, size, smallBias);
        const float radius = mix(minRadius, maxRadius, size);
        squares[i] = radius * radius;
    }
    return squares;
}

inline constexpr auto clumpRadii = puffRadiusSquares(0.5f, 1.0f, 0.5f);
inline constexpr auto detailRadii = puffRadiusSquares(0.6f, 0.95f, 0.0f);

// A turn by the angle whose cosine and sine these are, as the shader's
// mat2(0.8, 0.6, -0.6, 0.8) turns one octave against the last.
[[nodiscard]] inline Vec2 turn(Vec2 p, float cosine, float sine)
{
    return { cosine * p.x - sine * p.y, sine * p.x + cosine * p.y };
}

} // namespace detail

[[nodiscard]] inline uint32_t hashBits(int32_t x, int32_t y)
{
    uint32_t h = (static_cast<uint32_t>(x) * 0x8da6b343u) ^
        (static_cast<uint32_t>(y) * 0xd8163841u);
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

[[nodiscard]] inline float simplexCorner(int32_t x, int32_t y, Vec2 offset)
{
    constexpr float diagonal = 0.7071067812f;
    static constexpr std::array<Vec2, 8> gradients { {
        { 1.0f, 0.0f }, { -1.0f, 0.0f },
        { 0.0f, 1.0f }, { 0.0f, -1.0f },
        { diagonal, diagonal }, { -diagonal, diagonal },
        { diagonal, -diagonal }, { -diagonal, -diagonal },
    } };
    // The integer part of the shader's unit hash times eight is its top three bits.
    const Vec2 gradient = gradients[hashBits(x, y) >> 29];
    const float radius = std::max(
        0.5f - (offset.x * offset.x + offset.y * offset.y), 0.0f);
    const float radius2 = radius * radius;
    return radius2 * radius2 *
        (gradient.x * offset.x + gradient.y * offset.y);
}

// skyCloudBillowNoise's value, around one half.
[[nodiscard]] inline float billowNoise(Vec2 p)
{
    constexpr float skew = 0.3660254038f;
    constexpr float unskew = 0.2113248654f;
    const float skewed = (p.x + p.y) * skew;
    const float floorX = std::floor(p.x + skewed);
    const float floorY = std::floor(p.y + skewed);
    const auto x = static_cast<int32_t>(floorX);
    const auto y = static_cast<int32_t>(floorY);
    const float unskewed = static_cast<float>(x + y) * unskew;
    const Vec2 offset {
        p.x - (floorX - unskewed),
        p.y - (floorY - unskewed),
    };
    const bool alongX = offset.x > offset.y;
    const int32_t stepX = alongX ? 1 : 0;
    const int32_t stepY = alongX ? 0 : 1;
    const float field = simplexCorner(x, y, offset) +
        simplexCorner(x + stepX, y + stepY, {
            offset.x - static_cast<float>(stepX) + unskew,
            offset.y - static_cast<float>(stepY) + unskew }) +
        simplexCorner(x + 1, y + 1, {
            offset.x - 1.0f + 2.0f * unskew,
            offset.y - 1.0f + 2.0f * unskew });
    return 0.5f + field * 41.664f;
}

// skyCloudPuffs' height.
[[nodiscard]] inline float puffs(
    Vec2 p, float presence, const std::array<float, 256>& radiusSquares)
{
    const float floorX = std::floor(p.x);
    const float floorY = std::floor(p.y);
    const auto cellX = static_cast<int32_t>(floorX);
    const auto cellY = static_cast<int32_t>(floorY);
    const Vec2 local { p.x - floorX, p.y - floorY };
    float sum = 0.0f;
    for (int32_t y = -1; y <= 1; ++y) {
        for (int32_t x = -1; x <= 1; ++x) {
            const uint32_t bits = hashBits(cellX + x, cellY + y);
            if (static_cast<float>(bits >> 24) >= presence * 256.0f) {
                continue;
            }
            const Vec2 jitter {
                static_cast<float>(bits & 255u) * (1.0f / 256.0f),
                static_cast<float>((bits >> 8) & 255u) * (1.0f / 256.0f),
            };
            const float radius2 = radiusSquares[(bits >> 16) & 255u];
            const Vec2 toCenter {
                static_cast<float>(x) + jitter.x - local.x,
                static_cast<float>(y) + jitter.y - local.y,
            };
            const float t = std::max(
                1.0f - (toCenter.x * toCenter.x + toCenter.y * toCenter.y) /
                    radius2,
                0.0f);
            const float t2 = t * t;
            sum += t2 * t2 * t2;
        }
    }
    return sum == 0.0f ? 0.0f : std::cbrt(sum);
}

// skyCloudField's value.
[[nodiscard]] inline float field(Vec2 p, float time)
{
    float value = 0.0f;
    float frequency = 0.42f;
    float amplitude = 0.57f;
    float cosine = 0.8f;
    float sine = 0.6f;
    for (int octave = 0; octave < 4; ++octave) {
        const float index = static_cast<float>(octave);
        const Vec2 turned = detail::turn(p, cosine, sine);
        value += billowNoise({
            turned.x * frequency + 13.7f * index + time * 0.008f * index,
            turned.y * frequency + 9.2f * index + time * -0.005f * index,
        }) * amplitude;
        frequency *= 2.03f;
        amplitude *= 0.48f;
        const float nextCosine = cosine * 0.8f - sine * 0.6f;
        sine = sine * 0.8f + cosine * 0.6f;
        cosine = nextCosine;
    }
    return value / 1.039f;
}

// skyCloudPlace: a world position on a bank's plane, as a place in the bank.
[[nodiscard]] inline Vec2 place(const Bank& bank, Vec2 world, float time)
{
    return {
        world.x * bank.scale + bank.wind.x * time + bank.seed.x,
        world.y * bank.scale + bank.wind.y * time + bank.seed.y,
    };
}

// skyCloudCover: how much of what lies behind it a bank hides at one of
// its places. Zero in open sky, exactly, and short of one in the thickest
// cloud.
[[nodiscard]] inline float cover(
    Vec2 p, float time, float coverage, float opacity, float fineDetail)
{
    const Vec2 rimWarp {
        billowNoise({ p.x * rimWarpFrequency + 5.3f,
            p.y * rimWarpFrequency - 14.1f }) - 0.5f,
        billowNoise({ p.x * rimWarpFrequency - 31.7f,
            p.y * rimWarpFrequency + 8.9f }) - 0.5f,
    };
    const Vec2 q {
        p.x + rimWarp.x * rimWarpAmount,
        p.y + rimWarp.y * rimWarpAmount,
    };
    const float clumps = puffs(
        { q.x * clumpFrequency + 3.7f, q.y * clumpFrequency - 1.3f },
        0.42f, detail::clumpRadii);
    const float erosionReach =
        0.5f * erosionAmount * smoothstep(0.0f, 0.3f, clumps);
    constexpr float detailReach =
        0.5f * (lobeAmount + crumbAmount + textureAmount);
    if (clumps + detailReach + erosionReach <= coverage) {
        return 0.0f;
    }
    const float lobes = puffs(
        { q.x * lobeFrequency - 11.9f + time * 0.006f,
            q.y * lobeFrequency + 6.2f + time * -0.004f },
        1.0f, detail::detailRadii);
    const float shaped = clumps + lobeAmount * (std::min(lobes, 1.0f) - 0.5f);
    // If even the largest crumb fails the next test, leave it unsampled.
    if (shaped + 0.5f * crumbAmount + 0.5f * textureAmount + erosionReach <= coverage) {
        return 0.0f;
    }
    const float crumbs = puffs(
        { q.x * crumbFrequency + 21.4f + time * -0.009f,
            q.y * crumbFrequency + 15.8f + time * 0.007f },
        1.0f, detail::detailRadii);
    const float shape = shaped + crumbAmount * (std::min(crumbs, 1.0f) - 0.5f);
    if (shape + 0.5f * textureAmount + erosionReach <= coverage) {
        return 0.0f;
    }

    const Vec2 warp {
        billowNoise({ p.x * warpFrequency + 17.2f,
            p.y * warpFrequency + 17.2f }) - 0.5f,
        billowNoise({ p.x * warpFrequency - 8.4f,
            p.y * warpFrequency - 8.4f }) - 0.5f,
    };
    const float texture = field(
        { p.x + warp.x * warpStrength, p.y + warp.y * warpStrength }, time);
    const float coarseErosion = billowNoise({
        p.x * erosionFrequency + 61.3f + time * 0.010f,
        p.y * erosionFrequency - 47.9f + time * -0.006f,
    });
    float fine = 0.5f;
    if (fineDetail != 0.0f) {
        const Vec2 turned = detail::turn(p, 0.8f, 0.6f);
        const float fineErosion = billowNoise({
            turned.x * (erosionFrequency * 2.17f) - 18.6f + time * -0.016f,
            turned.y * (erosionFrequency * 2.17f) + 73.2f + time * 0.012f,
        });
        fine = detail::mix(0.5f, fineErosion, fineDetail);
    }
    const float erosion = coarseErosion * 0.62f + fine * 0.38f;
    const float density = shape + textureAmount * (texture - 0.5f) +
        erosionReach * (1.0f - 2.0f * erosion);
    const float body = smoothstep(coverage, coverage + edge, density);
    if (body == 0.0f) return 0.0f;
    const float thicknessNoise =
        billowNoise({ p.x * 0.8f - 27.3f, p.y * 0.8f + 41.9f });
    const float thickness = detail::mix(0.40f, 1.15f, smoothstep(
        0.32f, 0.68f, detail::mix(thicknessNoise, texture, 0.35f)));
    return 1.0f - std::exp(-body * opacity * thickness);
}

// skyCloudVisibility and skyCloudFineDetail, for a unit ray.
[[nodiscard]] inline float visibility(Vec3 ray)
{
    return smoothstep(0.015f, 0.16f, -ray.z);
}

[[nodiscard]] inline float fineDetail(Vec3 ray)
{
    return smoothstep(0.2f, 0.5f, -ray.z);
}

// skyCloudOpening's x: how much of what lies below all three banks a unit
// ray from `eye` still sees. One through open sky, less through every cloud
// on the way.
[[nodiscard]] inline float opening(
    Vec3 eye, Vec3 ray, float time, float fineDetailScale)
{
    const float seen = visibility(ray);
    if (seen <= 0.0f) {
        return 1.0f;
    }
    const float fine = fineDetailScale * fineDetail(ray);
    float open = 1.0f;
    for (const Bank& bank : banks) {
        if (eye.z <= bank.height) {
            continue;
        }
        const float distanceToBank =
            (bank.height - eye.z) / std::min(ray.z, -0.001f);
        const Vec2 world {
            eye.x + ray.x * distanceToBank,
            eye.y + ray.y * distanceToBank,
        };
        open *= 1.0f - seen * cover(
            place(bank, world, time), time, bank.coverage, bank.opacity,
            fine);
    }
    return open;
}

} // namespace sokoban::skyClouds
