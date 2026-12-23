#pragma once

#include "engine/EditorTilePalette.hpp"
#include "engine/TileDecorations.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerUnderwaterPalette.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace sokoban::makerPaletteVariants {

inline constexpr std::array beamColors { BeamColor::Green,
                                         BeamColor::Orange,
                                         BeamColor::Pink,
                                         BeamColor::Blue,
                                         BeamColor::Yellow,
                                         BeamColor::Red };

// Palette families affect presentation only. Every option still chooses an
// exact authored tile, including its color, material variant and direction.
[[nodiscard]] constexpr TileType tileFamily(TileType tile)
{
    if (tileTypeIsBeamEmitter(tile)) return TileType::BeamEmitterGreenNorth;
    const auto* group = editorTilePalette::groupFor(tile);
    if (!group) return tile;
    // The Maker's wardrobe palette begins with the Rogue rather than the
    // Lorekeeper, so keep that existing entry as the family representative.
    if (group->name == "Wardrobe") return TileType::WardrobeRogue;
    return group->tiles[0];
}

[[nodiscard]] constexpr bool hasTileVariants(TileType tile)
{
    if (tileTypeIsBeamEmitter(tile)) return true;
    const auto* group = editorTilePalette::groupFor(tile);
    return group && group->count > 1 && !group->rotationOnly;
}

[[nodiscard]] constexpr bool supportsRandomTileVariation(TileType tile)
{
    return hasTileVariants(tile) &&
        (tileTypeIsGround(tile) || tileTypeIsWall(tile));
}

inline constexpr auto beamEmitterVariants = [] {
    std::array<TileType, beamColors.size() * 4> result {};
    for (std::size_t index = 0; index < result.size(); ++index)
        result[index] = beamEmitterTile(beamColors[index / 4], static_cast<uint32_t>(index % 4));
    return result;
}();

// Every tile by its own value, so that a tile outside any family has one
// variant to point at.
inline constexpr auto lonelyVariants = [] {
    std::array<TileType, tileTypeCount> result {};
    for (std::size_t index = 0; index < result.size(); ++index)
        result[index] = static_cast<TileType>(index);
    return result;
}();

// The palette asks for these many times a frame, so they are views of tables.
[[nodiscard]] constexpr std::span<const TileType> tileVariants(TileType tile)
{
    if (tileTypeIsBeamEmitter(tile)) return beamEmitterVariants;
    if (const auto* group = editorTilePalette::groupFor(tile)) return group->variants();
    return std::span(lonelyVariants).subspan(static_cast<std::size_t>(tile), 1);
}

[[nodiscard]] inline std::string_view tileFamilyLabel(TileType tile)
{
    if (tileTypeIsBeamEmitter(tile)) return tr(MakerText::BeamEmitter);
    if (const auto* group = editorTilePalette::groupFor(tile))
        return editorTilePalette::localizedName(*group);
    return tileTypeLocalizedName(tile);
}

[[nodiscard]] inline std::string_view tileVariantLabel(TileType tile)
{
    return tileTypeLocalizedName(tile);
}

[[nodiscard]] constexpr std::array<TileType, beamColors.size()> beamSwatches(
    TileType tile)
{
    const auto turns = beamEmitterOrientationQuarterTurns(tile).value_or(0);
    std::array<TileType, beamColors.size()> result {};
    for (std::size_t index = 0; index < result.size(); ++index)
        result[index] = beamEmitterTile(beamColors[index], turns);
    return result;
}

[[nodiscard]] inline std::optional<Vec4> tileSwatchColor(TileType tile)
{
    return tileTypeIsBeamEmitter(tile) ? std::optional { tileColor(tile) }
                                       : std::nullopt;
}

[[nodiscard]] constexpr Vec4 decorationColor(TileDecorations::Style style)
{
    if (const auto* underwater = makerUnderwaterPalette::find(style)) return underwater->color;
    switch (style) {
    case TileDecorations::Style::Pebbles:
        return { 0.72f, 0.76f, 0.72f, 1.0f };
    case TileDecorations::Style::Grass:
        return { 0.40f, 0.78f, 0.32f, 1.0f };
    case TileDecorations::Style::Moss:
        return { 0.61f, 0.73f, 0.27f, 1.0f };
    case TileDecorations::Style::Leaves:
        return { 0.93f, 0.53f, 0.21f, 1.0f };
    case TileDecorations::Style::Flowers:
        return { 0.86f, 0.55f, 0.86f, 1.0f };
    case TileDecorations::Style::Hedge:
        return { 0.18f, 0.46f, 0.20f, 1.0f };
    case TileDecorations::Style::SnowDrift:
    case TileDecorations::Style::SnowCap:
        return { 0.86f, 0.92f, 1.0f, 1.0f };
    case TileDecorations::Style::Reeds:
        return { 0.55f, 0.66f, 0.30f, 1.0f };
    case TileDecorations::Style::DryStone:
        return { 0.72f, 0.69f, 0.61f, 1.0f };
    case TileDecorations::Style::SandDrift:
        return { 0.93f, 0.80f, 0.58f, 1.0f };
    case TileDecorations::Style::Ferns:
        return { 0.42f, 0.66f, 0.24f, 1.0f };
    case TileDecorations::Style::Shore:
        return { 0.95f, 0.78f, 0.66f, 1.0f };
    case TileDecorations::Style::Scree:
        return { 0.42f, 0.47f, 0.54f, 1.0f };
    case TileDecorations::Style::Tufts:
        return { 0.86f, 0.72f, 0.42f, 1.0f };
    case TileDecorations::Style::Pine:
        return { 0.56f, 0.26f, 0.10f, 1.0f };
    case TileDecorations::Style::Fence:
        return { 0.79f, 0.58f, 0.33f, 1.0f };
    case TileDecorations::Style::LogRail:
        return { 0.62f, 0.45f, 0.29f, 1.0f };
    case TileDecorations::Style::Rope:
        return { 0.90f, 0.75f, 0.49f, 1.0f };
    case TileDecorations::Style::Wattle:
        return { 0.76f, 0.62f, 0.40f, 1.0f };
    case TileDecorations::Style::IronRailing:
        return { 0.52f, 0.55f, 0.62f, 1.0f };
    case TileDecorations::Style::SnowFence:
        return { 0.84f, 0.40f, 0.26f, 1.0f };
    default:
        break;
    }
    return { 0.40f, 0.78f, 0.32f, 1.0f };
}

// A small plan view shows the actual decorated sides, independently of the
// mesh's visual variation. Bright edge marks distinguish adjacent, opposite
// and three-sided layouts even at thumbnail size.
inline void drawDecorationOrientation(
    UiContext& ui,
    UiRect bounds,
    TileDecorations::Brush brush,
    bool selected)
{
    const float size = std::min(bounds.size.x, bounds.size.y);
    if (size <= 0.0f) return;
    const Vec2 origin =
        bounds.position + (bounds.size - Vec2 { size, size }) * 0.5f;
    const float unit = size / 32.0f;
    const auto shape =
        [&](Vec2 position, Vec2 dimensions, Vec4 color, float radius = 0.0f) {
            ui.rect(
                { origin + position * unit, dimensions * unit },
                color,
                radius * unit);
        };
    const Vec4 outline = selected ? Vec4 { 0.52f, 0.87f, 0.78f, 1.0f }
                                  : Vec4 { 0.29f, 0.36f, 0.35f, 1.0f };
    shape({ 2, 2 }, { 28, 28 }, outline, 5);
    shape({ 3.5f, 3.5f }, { 25, 25 }, { 0.12f, 0.16f, 0.16f, 1.0f }, 4);
    shape({ 7, 7 }, { 18, 18 }, { 0.23f, 0.28f, 0.27f, 1.0f }, 2);
    // A seam in the underlying tile makes its square footprint unambiguous.
    shape({ 15.5f, 8 }, { 1, 16 }, { 0.19f, 0.23f, 0.23f, 1.0f });
    shape({ 8, 15.5f }, { 16, 1 }, { 0.19f, 0.23f, 0.23f, 1.0f });
    if (brush.style == TileDecorations::Style::Fence)
        brush.layout = TileDecorations::Layout::Edge;
    const uint8_t mask = TileDecorations::edgeMask(brush);
    const Vec4 color = decorationColor(brush.style);
    constexpr std::array positions {
        Vec2 { 7, 5 }, Vec2 { 24, 7 }, Vec2 { 7, 24 }, Vec2 { 5, 7 }
    };
    for (uint32_t edge = 0; edge < positions.size(); ++edge) {
        if ((mask & (1U << edge)) == 0) continue;
        const bool horizontal = edge % 2 == 0;
        const Vec2 start = positions[edge];
        const auto along = [&](float value) {
            return start + (horizontal ? Vec2 { value, 0 } : Vec2 { 0, value });
        };
        if (TileDecorations::isSectionStyle(brush.style)) {
            shape(
                start, horizontal ? Vec2 { 18, 3 } : Vec2 { 3, 18 }, color, 1);
            for (const float value : { 0.0f, 16.0f })
                shape(along(value) - Vec2 { 0.5f, 0.5f }, { 4, 4 }, color, 1);
        } else if (brush.style == TileDecorations::Style::Grass) {
            for (uint32_t blade = 0; blade < 5; ++blade) {
                const float length = blade % 2 == 0 ? 5.0f : 3.5f;
                shape(
                    along(static_cast<float>(blade) * 3.5f),
                    horizontal ? Vec2 { 2, length } : Vec2 { length, 2 },
                    color,
                    0.8f);
            }
        } else {
            for (uint32_t patch = 0; patch < 4; ++patch) {
                const float width = patch % 2 == 0 ? 4.5f : 3.2f;
                const Vec2 dimensions =
                    horizontal ? Vec2 { width, 3.5f } : Vec2 { 3.5f, width };
                shape(
                    along(static_cast<float>(patch) * 4.5f),
                    dimensions,
                    color,
                    brush.style == TileDecorations::Style::Leaves ? 1.0f
                                                                  : 2.0f);
            }
        }
    }
}

inline void drawTileOrientation(
    UiContext& ui,
    UiRect bounds,
    uint32_t quarterTurns,
    Vec4 color)
{
    const float size = std::min(bounds.size.x, bounds.size.y);
    if (size <= 0.0f) return;
    const float unit = size / 10.0f;
    const Vec2 origin = bounds.position +
        (bounds.size - Vec2 { size, size }) * 0.5f + Vec2 { 1.5f, 1.5f } * unit;
    // Draw the arrow itself so these controls do not depend on a font having
    // Unicode arrow glyphs. Each horizontal run rotates around the same square.
    for (int row = 0; row < 7; ++row) {
        const int width = row < 4 ? 1 + row * 2 : 1;
        int x = (7 - width) / 2;
        int y = row;
        int w = width;
        int h = 1;
        for (uint32_t turn = 0; turn < quarterTurns % 4; ++turn) {
            const int previousX = x;
            x = 7 - y - h;
            y = previousX;
            std::swap(w, h);
        }
        ui.rect(
            { origin +
                  Vec2 { static_cast<float>(x), static_cast<float>(y) } * unit,
              Vec2 { static_cast<float>(w), static_cast<float>(h) } * unit },
            color);
    }
}

} // namespace sokoban::makerPaletteVariants
