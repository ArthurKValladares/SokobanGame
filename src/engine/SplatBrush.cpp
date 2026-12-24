#include "engine/SplatBrush.hpp"

namespace sokoban {
namespace {

// Coverage at `distance` texels from the centre of a disc, in 0..1.
//
// hardness 1 is a flat disc, hardness 0 feathers all the way from the centre.
// The outermost texel always feathers a little regardless, so a hard brush has
// a smooth boundary instead of a stair-stepped one.
float falloff(float distance, float radius, float hardness)
{
    if (radius <= 0.0f || distance >= radius) return 0.0f;
    const float rim = std::min(1.0f, radius * 0.5f);
    const float solid = std::clamp(hardness, 0.0f, 1.0f) * radius;
    const float featherStart = std::min(solid, radius - rim);
    if (distance <= featherStart) return 1.0f;
    // Smoothstep, so the edge has no visible banding where it meets the
    // untouched map.
    return 1.0f - smoothstep((distance - featherStart) / (radius - featherStart));
}

// A number in [0, 1) for a point of a grid.
float gridValue(int x, int y, uint32_t key)
{
    const uint32_t mixed = mix(static_cast<uint32_t>(x) * 0x8da6b343U ^ static_cast<uint32_t>(y) * 0xd8163841U ^ key);
    return static_cast<float>(mixed >> 8) * (1.0f / 16777216.0f);
}

float valueNoise(Vec2 point, uint32_t key)
{
    const float left = std::floor(point.x);
    const float top = std::floor(point.y);
    const int x = static_cast<int>(left);
    const int y = static_cast<int>(top);
    const float across = smoothstep(point.x - left);
    const float down = smoothstep(point.y - top);
    return lerp(lerp(gridValue(x, y, key), gridValue(x + 1, y, key), across),
        lerp(gridValue(x, y + 1, key), gridValue(x + 1, y + 1, key), across), down);
}

// Uneven patches with ragged outlines, spread over most of 0..1.
float grainNoise(Vec2 point)
{
    const float sum = valueNoise(point, 0x51ed270bU) * 0.55f +
        valueNoise(point * 2.17f, 0x2f6b1d35U) * 0.29f + valueNoise(point * 4.61f, 0x6c8e9cf5U) * 0.16f;
    return std::clamp((sum - 0.5f) * 1.9f + 0.5f, 0.0f, 1.0f);
}

struct Blob {
    Vec2 center;
    float radius;
};
// Inside the unit circle, and uneven on purpose.
constexpr std::array splatterBlobs {
    Blob { { -0.08f, 0.05f }, 0.30f }, Blob { { 0.42f, -0.22f }, 0.21f }, Blob { { -0.46f, -0.34f }, 0.23f },
    Blob { { 0.20f, 0.52f }, 0.19f }, Blob { { -0.52f, 0.36f }, 0.15f }, Blob { { 0.68f, 0.24f }, 0.14f },
    Blob { { 0.06f, -0.62f }, 0.16f }, Blob { { -0.80f, 0.02f }, 0.10f }, Blob { { 0.58f, -0.62f }, 0.10f },
    Blob { { -0.22f, 0.78f }, 0.11f }, Blob { { 0.55f, 0.66f }, 0.08f }, Blob { { -0.40f, -0.80f }, 0.07f },
    Blob { { 0.90f, -0.10f }, 0.06f }, Blob { { -0.72f, 0.60f }, 0.05f },
};

} // namespace

bool validSplatBrush(const SplatBrush& brush)
{
    return std::ranges::all_of(splatBrushFields, [&](const SplatBrushFieldInfo& field) {
        // False for what is not a number.
        const float value = brush.*field.value;
        return value >= field.minimum && value <= field.maximum;
    });
}

void stepSplatBrush(SplatBrush& brush, SplatBrushField field, int steps)
{
    const auto& info = splatBrushField(field);
    float& value = brush.*info.value;
    const float moved = field == SplatBrushField::Radius
        ? value * std::pow(1.15f, static_cast<float>(steps))
        : value + info.step * static_cast<float>(steps);
    value = std::clamp(moved, info.minimum, info.maximum);
}

void turnSplatBrush(SplatBrush& brush, float degrees)
{
    const float turned = std::fmod(brush.angleDegrees + degrees, 360.0f);
    brush.angleDegrees = turned < 0.0f ? turned + 360.0f : turned;
}

SplatBrush withSplatPreset(const SplatBrush& brush, const SplatBrushPreset& preset)
{
    SplatBrush result = preset.brush;
    result.radiusTiles = brush.radiusTiles;
    result.opacity = brush.opacity;
    result.color = brush.color;
    result.tool = brush.tool;
    result.smoothing = brush.smoothing;
    result.protectedLayers = brush.protectedLayers;
    return result;
}

SplatDabShape::SplatDabShape(const SplatDab& dab, const SplatBrush& brush)
    : tip_(brush.tip)
    , radius_(dab.radiusTiles * texelsPerTile)
    , hardness_(brush.hardness)
    , cosine_(std::cos(dab.angleDegrees * (pi / 180.0f)))
    , sine_(std::sin(dab.angleDegrees * (pi / 180.0f)))
{
}

float SplatDabShape::coverage(Vec2 offset) const
{
    if (tip_ == SplatBrush::Tip::Round) return falloff(length(offset), radius_, hardness_);
    const Vec2 turned { offset.x * cosine_ + offset.y * sine_, offset.y * cosine_ - offset.x * sine_ };
    switch (tip_) {
    case SplatBrush::Tip::Square:
        return falloff(std::max(std::abs(turned.x), std::abs(turned.y)), radius_, hardness_);
    case SplatBrush::Tip::Splatter: {
        if (lengthSquared(offset) >= radius_ * radius_) return 0.0f;
        // Bent out of shape, as no drop is a perfect circle.
        const Vec2 place = turned / radius_ * 4.5f + Vec2 { 40.0f, 40.0f };
        const Vec2 bent = turned +
            Vec2 { valueNoise(place, 0x7f4a7c15U) - 0.5f, valueNoise(place, 0x94d049bbU) - 0.5f } * (radius_ * 0.24f);
        float strongest = 0.0f;
        for (const Blob& blob : splatterBlobs) {
            strongest = std::max(strongest,
                falloff(distance(bent, blob.center * radius_), blob.radius * radius_, hardness_));
        }
        // The outline still holds them all.
        return std::min(strongest, falloff(length(offset), radius_, 0.9f));
    }
    default: {
        const float disc = falloff(length(offset), radius_, hardness_);
        if (disc <= 0.0f) return 0.0f;
        const float streak = valueNoise({ turned.y / radius_ * 9.0f + 40.0f, 0.0f }, 0x1b873593U);
        return disc * smoothstep(0.22f, 0.7f, streak);
    }
    }
}

float SplatDabShape::extentTexels() const
{
    return tip_ == SplatBrush::Tip::Square ? radius_ * (std::abs(cosine_) + std::abs(sine_)) : radius_;
}

float SplatDabShape::edgeTexels(Vec2 direction) const
{
    if (tip_ != SplatBrush::Tip::Square) return radius_;
    return radius_ / std::max(std::abs(direction.x * cosine_ + direction.y * sine_),
        std::abs(direction.y * cosine_ - direction.x * sine_));
}

float splatGrain(float coverage, Vec2 tiles, const SplatBrush& brush)
{
    if (brush.grain <= 0.0f || coverage <= 0.0f) return coverage;
    const float noise = grainNoise(tiles / brush.grainTiles);
    // Solid paint keeps to where the noise is low enough, and the soft edge
    // gives way first.
    const float left = coverage - noise * brush.grain * 1.25f;
    // More grain also turns a soft edge into a ragged one.
    return lerp(coverage, 1.0f, brush.grain) * smoothstep(0.0f, 0.36f * brush.grain, left);
}

float addSplatCoverage(float before, float dab, const SplatBrush& brush)
{
    const float target = dab * std::clamp(brush.opacity, 0.0f, 1.0f);
    if (target <= before) return before;
    // Every texel stops at its own share of the brush. That keeps a soft brush
    // soft however many dabs land on it.
    return brush.flow >= 1.0f ? target : std::min(target, before + target * brush.flow);
}

SplatDab SplatStroke::dab(Vec2 position, float heading)
{
    SplatDab result { position, brush_.radiusTiles, brush_.angleDegrees + (brush_.followStroke ? heading : 0.0f) };
    if (brush_.sizeJitter > 0.0f) {
        result.radiusTiles = std::max(result.radiusTiles * (1.0f - brush_.sizeJitter * random_.next()),
            1.0f / SplatDabShape::texelsPerTile);
    }
    if (brush_.angleJitter > 0.0f) result.angleDegrees += brush_.angleJitter * random_.between(-180.0f, 180.0f);
    if (brush_.scatter > 0.0f) {
        const float direction = random_.next() * twoPi;
        // The root spreads the dabs evenly over the circle.
        const float away = std::sqrt(random_.next()) * brush_.scatter * brush_.radiusTiles;
        result.center += Vec2 { std::cos(direction), std::sin(direction) } * away;
    }
    return result;
}

const std::array<float, SplatBrushPreview::columns * SplatBrushPreview::rows>& SplatBrushPreview::stroke(
    const SplatBrush& brush)
{
    constexpr float cellsPerTile = 16.0f;
    // As large as the strip has room for, with the grain in proportion.
    SplatBrush drawn = brush;
    drawn.radiusTiles = 0.42f;
    drawn.smoothing = 0.0f;
    drawn.color = {};
    drawn.tool = {};
    drawn.protectedLayers = 0;
    if (drawn.grain > 0.0f) {
        drawn.grainTiles = std::max(brush.grainTiles * drawn.radiusTiles / std::max(brush.radiusTiles, 0.01f), 0.14f);
    }
    if (shown_ == drawn) return coverage_;
    shown_ = drawn;
    coverage_.fill(0.0f);

    const auto print = [&](const SplatDab& dab) {
        const SplatDabShape shape(dab, drawn);
        const Vec2 center = dab.center * cellsPerTile;
        const float reach = shape.extentTexels() / SplatDabShape::texelsPerTile * cellsPerTile;
        const auto from = [](float value) { return static_cast<std::size_t>(std::max(0.0f, std::floor(value))); };
        const auto to = [](float value, std::size_t size) {
            return std::min(size, static_cast<std::size_t>(std::max(0.0f, std::ceil(value))));
        };
        for (std::size_t row = from(center.y - reach); row < to(center.y + reach, rows); ++row) {
            for (std::size_t column = from(center.x - reach); column < to(center.x + reach, columns); ++column) {
                const Vec2 point = Vec2 { static_cast<float>(column) + 0.5f, static_cast<float>(row) + 0.5f } /
                    cellsPerTile;
                float& cell = coverage_[row * columns + column];
                const float covered = shape.coverage((point - dab.center) * SplatDabShape::texelsPerTile);
                cell = addSplatCoverage(cell, splatGrain(covered, point, drawn), drawn);
            }
        }
    };
    constexpr int segments = 32;
    const Vec2 size { static_cast<float>(columns) / cellsPerTile, static_cast<float>(rows) / cellsPerTile };
    SplatStroke path(drawn, 7);
    for (int segment = 0; segment <= segments; ++segment) {
        const float along = static_cast<float>(segment) / static_cast<float>(segments);
        path.moveTo({ lerp(0.55f, size.x - 0.55f, along), size.y * (0.5f - 0.16f * std::sin(along * twoPi)) }, print);
    }
    path.lift(print);
    return coverage_;
}

} // namespace sokoban
