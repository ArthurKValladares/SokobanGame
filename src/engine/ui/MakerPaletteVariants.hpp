#pragma once

#include "engine/EditorTilePalette.hpp"
#include "engine/TileDecorations.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/MakerDecorationPalette.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace sokoban::makerPaletteVariants {

inline constexpr std::array beamColors { BeamColor::Green,
                                         BeamColor::Orange,
                                         BeamColor::Pink,
                                         BeamColor::Blue,
                                         BeamColor::Yellow,
                                         BeamColor::Red };

// Whether this is an emitter with four directions. The ones that shine up are a
// family of their own.
[[nodiscard]] constexpr bool aimsToTheSide(TileType tile)
{
    return tileTypeIsBeamEmitter(tile) && beamEmitterVertical(tile) == 0;
}

// Palette families affect presentation only. Every option still chooses an
// exact authored tile, including its color, material variant and direction.
[[nodiscard]] constexpr TileType tileFamily(TileType tile)
{
    if (aimsToTheSide(tile)) return beamEmitterTile(BeamColor::Green, 0, tileTypeIsCrystalBeamEmitter(tile));
    const auto* group = editorTilePalette::groupFor(tile);
    if (!group) return tile;
    // The Maker's wardrobe palette begins with the Rogue rather than the
    // Lorekeeper, so keep that existing entry as the family representative.
    if (group->name == "Wardrobe") return TileType::WardrobeRogue;
    return group->tiles[0];
}

[[nodiscard]] constexpr bool sameTileFamily(TileType a, TileType b)
{
    return tileFamily(a) == tileFamily(b);
}

[[nodiscard]] constexpr bool hasTileVariants(TileType tile)
{
    if (aimsToTheSide(tile)) return true;
    const auto* group = editorTilePalette::groupFor(tile);
    return group && group->count > 1 && !group->rotationOnly;
}

[[nodiscard]] constexpr bool supportsRandomTileVariation(TileType tile)
{
    return hasTileVariants(tile) &&
        (tileTypeIsGround(tile) || tileTypeIsWall(tile));
}

// The plain ones, then those in crystal.
inline constexpr auto beamEmitterVariants = [] {
    std::array<std::array<TileType, beamColors.size() * 4>, 2> result {};
    for (std::size_t crystal = 0; crystal < result.size(); ++crystal)
        for (std::size_t index = 0; index < result[crystal].size(); ++index)
            result[crystal][index] = beamEmitterTile(
                beamColors[index / 4], static_cast<uint32_t>(index % 4), crystal != 0);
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
    if (aimsToTheSide(tile)) return beamEmitterVariants[tileTypeIsCrystalBeamEmitter(tile) ? 1 : 0];
    if (const auto* group = editorTilePalette::groupFor(tile)) return group->variants();
    return std::span(lonelyVariants).subspan(static_cast<std::size_t>(tile), 1);
}

[[nodiscard]] inline std::string_view tileFamilyLabel(TileType tile)
{
    if (aimsToTheSide(tile))
        return tr(tileTypeIsCrystalBeamEmitter(tile) ? MakerText::CrystalBeamEmitter : MakerText::BeamEmitter);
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
    const auto turns = tileTypeQuarterTurns(tile).value_or(0);
    const int vertical = beamEmitterVertical(tile);
    const bool crystal = tileTypeIsCrystalBeamEmitter(tile);
    std::array<TileType, beamColors.size()> result {};
    for (std::size_t index = 0; index < result.size(); ++index)
        result[index] = vertical != 0 ? beamEmitterVerticalTile(beamColors[index], vertical, crystal)
                           : beamEmitterTile(beamColors[index], turns, crystal);
    return result;
}

[[nodiscard]] inline std::optional<Vec4> tileSwatchColor(TileType tile)
{
    return tileTypeIsBeamEmitter(tile) ? std::optional { tileColor(tile) }
                                       : std::nullopt;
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
    const Vec4 color = makerDecorationPalette::entryFor(brush.style).color;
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

} // namespace sokoban::makerPaletteVariants
