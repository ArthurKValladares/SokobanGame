#pragma once

#include "engine/Math.hpp"
#include "engine/render/KeyedRandom.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace sokoban {

// How ground paint is put down: the brush, the dabs a stroke is made of, and
// how strongly one dab covers a point. SplatCanvas applies the dabs to a map.
struct SplatBrush {
    enum class Color : uint8_t {
        Layer0 = 0,
        Layer1 = 1,
        Layer2 = 2,
        Layer3 = 3,
        // Legacy names retained for callers painting the original two layers.
        Black = Layer0,
        White = Layer1,
    };
    enum class Tool : uint8_t {
        // Adds the selected texture.
        Paint,
        // Evens out the blend under the brush. Uses no texture.
        Smooth,
        // Puts the selected texture where the one under the pointer is.
        Fill,
    };
    static constexpr int toolCount = 3;
    enum class Tip : uint8_t {
        Round,
        Square,
        // A handful of blobs inside the circle.
        Splatter,
        // Streaks along the tip's own x axis.
        Bristle,
    };

    // Radius in board tiles, so a brush keeps its physical size no matter
    // how far the camera is zoomed or how large the board is.
    float radiusTiles = 1.0f;
    // 0 = fully feathered from the centre out, 1 = hard edge.
    float hardness = 0.5f;
    // Maximum weight change a single stroke can apply at full strength.
    float opacity = 1.0f;
    Color color = Color::White;
    Tool tool = Tool::Paint;
    Tip tip = Tip::Round;
    // The part of the opacity that one dab puts down. Under 1, a stroke gets
    // stronger where its dabs overlap or it crosses itself.
    float flow = 1.0f;
    // Between two dabs, in radii.
    float spacing = 0.25f;
    // How far a dab may land beside the stroke, in radii.
    float scatter = 0.0f;
    // How much smaller than the brush a dab may be, 0 to 1.
    float sizeJitter = 0.0f;
    float angleDegrees = 0.0f;
    // 1 turns every dab any way at all.
    float angleJitter = 0.0f;
    // Breaks up the paint, its soft edge first. The pattern lies still on the
    // ground, so that strokes over the same place leave the same gaps.
    float grain = 0.0f;
    float grainTiles = 0.35f;
    // The paint trails the pointer by this many tiles, which irons out a
    // shaky line.
    float smoothing = 0.0f;
    // Turns the tip with the stroke.
    bool followStroke = false;
    // One bit for each layer whose weight no stroke may lower.
    uint8_t protectedLayers = 0;

    [[nodiscard]] bool protects(uint32_t layer) const { return (protectedLayers >> layer & 1u) != 0; }
    bool operator==(const SplatBrush&) const = default;
};

// The numbers of a brush, for everything that lists, checks or steps them.
enum class SplatBrushField : uint8_t {
    Radius, Hardness, Opacity, Flow, Spacing, Scatter, SizeJitter, Angle, AngleJitter, Grain, GrainSize, Smoothing,
};
struct SplatBrushFieldInfo {
    SplatBrushField field;
    float SplatBrush::* value;
    float step;
    float minimum;
    // Typing may go further than a slider does.
    float sliderMaximum;
    float maximum;
};
inline constexpr std::array splatBrushFields {
    SplatBrushFieldInfo { SplatBrushField::Radius, &SplatBrush::radiusTiles, 0.25f, 0.1f, 8.0f, 64.0f },
    SplatBrushFieldInfo { SplatBrushField::Hardness, &SplatBrush::hardness, 0.05f, 0.0f, 1.0f, 1.0f },
    SplatBrushFieldInfo { SplatBrushField::Opacity, &SplatBrush::opacity, 0.05f, 0.01f, 1.0f, 1.0f },
    SplatBrushFieldInfo { SplatBrushField::Flow, &SplatBrush::flow, 0.05f, 0.01f, 1.0f, 1.0f },
    SplatBrushFieldInfo { SplatBrushField::Spacing, &SplatBrush::spacing, 0.05f, 0.1f, 4.0f, 10.0f },
    SplatBrushFieldInfo { SplatBrushField::Scatter, &SplatBrush::scatter, 0.1f, 0.0f, 3.0f, 10.0f },
    SplatBrushFieldInfo { SplatBrushField::SizeJitter, &SplatBrush::sizeJitter, 0.05f, 0.0f, 1.0f, 1.0f },
    SplatBrushFieldInfo { SplatBrushField::Angle, &SplatBrush::angleDegrees, 15.0f, 0.0f, 360.0f, 360.0f },
    SplatBrushFieldInfo { SplatBrushField::AngleJitter, &SplatBrush::angleJitter, 0.05f, 0.0f, 1.0f, 1.0f },
    SplatBrushFieldInfo { SplatBrushField::Grain, &SplatBrush::grain, 0.05f, 0.0f, 1.0f, 1.0f },
    SplatBrushFieldInfo { SplatBrushField::GrainSize, &SplatBrush::grainTiles, 0.05f, 0.05f, 2.0f, 8.0f },
    SplatBrushFieldInfo { SplatBrushField::Smoothing, &SplatBrush::smoothing, 0.1f, 0.0f, 3.0f, 8.0f },
};
static_assert([] {
    for (std::size_t i = 0; i < splatBrushFields.size(); ++i)
        if (static_cast<std::size_t>(splatBrushFields[i].field) != i) return false;
    return true;
}());

[[nodiscard]] constexpr const SplatBrushFieldInfo& splatBrushField(SplatBrushField field)
{
    return splatBrushFields[static_cast<std::size_t>(field)];
}
// Whether every number of the brush is one that it can have.
[[nodiscard]] bool validSplatBrush(const SplatBrush& brush);
// Moves a value by a number of its steps, within its limits. The radius goes
// by a part of itself, so that a step looks alike at every size.
void stepSplatBrush(SplatBrush& brush, SplatBrushField field, int steps);
// Turns the tip, coming round again at a full circle.
void turnSplatBrush(SplatBrush& brush, float degrees);

// A brush to start from.
struct SplatBrushPreset {
    std::string_view name; // For developer tools and tests.
    SplatBrush brush;
};
inline constexpr std::array splatBrushPresets {
    SplatBrushPreset { "Soft Round", { .hardness = 0.0f } },
    SplatBrushPreset { "Hard Round", { .hardness = 1.0f } },
    SplatBrushPreset { "Square", { .hardness = 1.0f, .tip = SplatBrush::Tip::Square } },
    SplatBrushPreset { "Rough", { .hardness = 0.35f, .grain = 0.7f } },
    SplatBrushPreset { "Splatter",
        { .hardness = 0.6f, .tip = SplatBrush::Tip::Splatter, .spacing = 1.1f, .scatter = 0.4f,
            .sizeJitter = 0.4f, .angleJitter = 1.0f } },
    SplatBrushPreset { "Dry", { .hardness = 0.6f, .tip = SplatBrush::Tip::Bristle, .spacing = 0.15f,
            .grain = 0.8f, .grainTiles = 0.2f, .followStroke = true } },
};
// The brush with the shape and the behaviour of a preset. Its size, opacity,
// texture, tool, smoothing and protected layers stay.
[[nodiscard]] SplatBrush withSplatPreset(const SplatBrush& brush, const SplatBrushPreset& preset);

// The texture of the brush and the one it had before, to go back and forth.
struct SplatTextureSwap {
    SplatBrush::Color current = SplatBrush {}.color;
    SplatBrush::Color other = SplatBrush::Color::Layer0;

    void follow(SplatBrush::Color color)
    {
        if (color != current) other = std::exchange(current, color);
    }
};

// One print of the brush's tip, in board tiles.
struct SplatDab {
    Vec2 center;
    float radiusTiles = 1.0f;
    float angleDegrees = 0.0f;

    [[nodiscard]] static SplatDab of(const SplatBrush& brush, Vec2 center)
    {
        return { center, brush.radiusTiles, brush.angleDegrees };
    }
    [[nodiscard]] SplatDab movedBy(Vec2 offset) const { return { center + offset, radiusTiles, angleDegrees }; }
};

// How a dab covers the points round it. Works in texels, because every edge
// has a feather of about a texel however hard the brush is.
class SplatDabShape {
public:
    static constexpr float texelsPerTile = 32.0f;

    SplatDabShape(const SplatDab& dab, const SplatBrush& brush);
    // From 0 to 1, without opacity, flow and grain.
    [[nodiscard]] float coverage(Vec2 offsetTexels) const;
    // Nothing is covered further out than this.
    [[nodiscard]] float extentTexels() const;
    // From the centre to the edge of the tip, towards a direction of length 1.
    [[nodiscard]] float edgeTexels(Vec2 direction) const;

private:
    SplatBrush::Tip tip_;
    float radius_;
    float hardness_;
    float cosine_;
    float sine_;
};

// What the brush's grain leaves of a coverage at a point of the ground.
[[nodiscard]] float splatGrain(float coverage, Vec2 tiles, const SplatBrush& brush);
// Coverage so far in a stroke, with one more dab over it.
[[nodiscard]] float addSplatCoverage(float before, float dab, const SplatBrush& brush);

// Where the dabs of one stroke go. It knows nothing of the maps, so that all
// the maps a stroke crosses get the same dabs, and they are as far apart
// whatever the frame rate is.
class SplatStroke {
public:
    SplatStroke() = default;
    SplatStroke(const SplatBrush& brush, uint32_t seed) : brush_(brush), random_(seed) {}

    [[nodiscard]] const SplatBrush& brush() const { return brush_; }
    // Where the pointer was last.
    [[nodiscard]] std::optional<Vec2> pointer() const { return pointer_; }

    // Visits the dabs on the way to a position. The first position has one.
    void moveTo(Vec2 position, const auto& visit)
    {
        pointer_ = position;
        if (!at_) {
            at_ = position;
            // A tip that follows the stroke has to see which way it goes.
            waiting_ = brush_.followStroke;
            if (!waiting_) visit(dab(position, 0.0f));
            untilNext_ = step();
            return;
        }
        const float ahead = distance(position, *at_) - brush_.smoothing;
        if (ahead > 0.0f) walk(ahead, position, visit);
    }
    // Draws what is left up to the pointer. The next position starts afresh.
    void lift(const auto& visit)
    {
        if (at_) {
            const float ahead = distance(*pointer_, *at_);
            if (ahead > 0.0f) walk(ahead, *pointer_, visit);
            if (waiting_) visit(dab(*at_, 0.0f));
        }
        waiting_ = false;
        at_.reset();
        pointer_.reset();
    }

private:
    // For a pointer that jumped.
    static constexpr float maximumDabs = 4096.0f;

    [[nodiscard]] float step() const
    {
        return std::max(brush_.radiusTiles * brush_.spacing, 1.0f / SplatDabShape::texelsPerTile);
    }
    void walk(float length, Vec2 towards, const auto& visit)
    {
        const Vec2 start = *at_;
        const Vec2 direction = normalize(towards - start);
        const float heading = std::atan2(direction.y, direction.x) * (180.0f / pi);
        const float between = std::max(step(), length / maximumDabs);
        if (waiting_) visit(dab(start, heading));
        waiting_ = false;
        float travelled = 0.0f;
        while (travelled + untilNext_ <= length) {
            travelled += untilNext_;
            untilNext_ = between;
            visit(dab(start + direction * travelled, heading));
        }
        untilNext_ -= length - travelled;
        at_ = start + direction * length;
    }
    [[nodiscard]] SplatDab dab(Vec2 position, float heading);

    SplatBrush brush_;
    Random random_ { 0 };
    std::optional<Vec2> at_;
    std::optional<Vec2> pointer_;
    float untilNext_ = 0.0f;
    bool waiting_ = false;
};

// A stroke of the brush in a strip, to show what its options do. Worked out
// again only when the brush changes, in storage it keeps.
class SplatBrushPreview {
public:
    static constexpr std::size_t columns = 96;
    static constexpr std::size_t rows = 24;

    // Coverage from 0 to 1, row by row.
    [[nodiscard]] const std::array<float, columns * rows>& stroke(const SplatBrush& brush);

private:
    std::optional<SplatBrush> shown_;
    std::array<float, columns * rows> coverage_ {};
};

} // namespace sokoban
