#pragma once

#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace sokoban::editorTilePalette {

// Only the palette is grouped. Brushes and board files still use the exact
// variant tile type chosen in the picker or with the eyedropper.
struct Group {
    // Identifies the group to tools and tests, so it stays English.
    std::string_view name;
    // The name that the Maker shows.
    MakerText label;
    std::array<TileType, std::max(groundRockVariantCount, characterRoster.size())> tiles;
    std::size_t count;
    // Direction variants remain available to saved boards and the eyedropper,
    // but share one selectable brush in the palette. Rotate changes direction.
    bool rotationOnly = false;

    [[nodiscard]] constexpr std::span<const TileType> variants() const
    {
        return { tiles.data(), count };
    }

    [[nodiscard]] constexpr bool contains(TileType tile) const
    {
        return sokoban::contains(variants(), tile);
    }
};

[[nodiscard]] constexpr Group groupOf(std::string_view name, MakerText label, TileRun tiles)
{
    Group group { name, label, {}, tiles.indexOf(tiles.last) + 1 };
    for (std::size_t index = 0; index < group.count; ++index) group.tiles[index] = tiles[index];
    return group;
}

// The first variant of ground and of stone walls is not next to the others.
[[nodiscard]] constexpr Group groupOf(
    std::string_view name, MakerText label, TileType first, TileRun others)
{
    Group group = groupOf(name, label, others);
    std::ranges::rotate(group.tiles, group.tiles.end() - 1);
    group.tiles[0] = first;
    ++group.count;
    return group;
}

[[nodiscard]] constexpr Group joinedWallGroup(std::string_view name, MakerText label, JoinedWall family)
{
    const TileType first = joinedWallTile(family);
    return groupOf(name, label, { first, TileRun { first, first }[joinedWallVariantCount - 1] });
}

[[nodiscard]] constexpr Group wardrobeGroup()
{
    Group group { "Wardrobe", MakerText::PaletteWardrobe, {}, characterRoster.size() };
    std::ranges::transform(characterRoster, group.tiles.begin(), &CharacterDefinition::wardrobeTile);
    return group;
}

// The directions of a tile.
[[nodiscard]] constexpr Group turning(std::string_view name, MakerText label, TileRun tiles)
{
    Group group = groupOf(name, label, tiles);
    group.rotationOnly = true;
    return group;
}

inline constexpr std::array groups {
    groupOf("Ground", MakerText::PaletteGround, TileType::Ground, groundRockTiles),
    groupOf("Wall", MakerText::PaletteWall, TileType::Wall, wallStoneTiles),
    groupOf("Cliff Wall", MakerText::PaletteCliffWall, cliffWallTiles),
    joinedWallGroup("Hedge Wall", MakerText::PaletteHedgeWall, JoinedWall::Hedge),
    joinedWallGroup("Sandstone Wall", MakerText::PaletteSandstoneWall, JoinedWall::Sandstone),
    joinedWallGroup("Basalt Wall", MakerText::PaletteBasaltWall, JoinedWall::Basalt),
    joinedWallGroup("Mossy Ruin Wall", MakerText::PaletteMossyRuinWall, JoinedWall::MossyRuin),
    joinedWallGroup("Log Palisade Wall", MakerText::PaletteLogPalisadeWall, JoinedWall::LogPalisade),
    joinedWallGroup("Adobe Wall", MakerText::PaletteAdobeWall, JoinedWall::Adobe),
    joinedWallGroup("Stacked Slate Wall", MakerText::PaletteStackedSlateWall, JoinedWall::StackedSlate),
    joinedWallGroup("Ice Block Wall", MakerText::PaletteIceBlockWall, JoinedWall::IceBlock),
    joinedWallGroup("Packed Snow Wall", MakerText::PalettePackedSnowWall, JoinedWall::PackedSnow),
    turning("Fence", MakerText::PaletteFence, fenceTiles),
    Group { "Conveyor", MakerText::PaletteConveyor,
        { TileType::ConveyorUp, TileType::ConveyorRight, TileType::ConveyorDown, TileType::ConveyorLeft }, 4, true },
    turning("Water Stream", MakerText::PaletteWaterStream, { TileType::StreamUp, TileType::StreamLeft }),
    turning("Mirror", MakerText::PaletteMirror, plainMirrorTiles),
    turning("Mirror Up", MakerText::PaletteMirrorUp, plainMirrorUpTiles),
    turning("Mirror Down", MakerText::PaletteMirrorDown, plainMirrorDownTiles),
    turning("Magic Mirror", MakerText::PaletteMagicMirror, magicMirrorTiles),
    turning("Crystal Magic Mirror", MakerText::PaletteCrystalMagicMirror, crystalMagicMirrorTiles),
    turning("Magic Mirror Up", MakerText::PaletteMagicMirrorUp, magicMirrorUpTiles),
    turning("Magic Mirror Down", MakerText::PaletteMagicMirrorDown, magicMirrorDownTiles),
    turning("Turret", MakerText::PaletteTurret, { TileType::TurretNorth, TileType::TurretWest }),
    turning("Robot", MakerText::PaletteRobot, { TileType::RobotNorth, TileType::RobotWest }),
    turning("Green Beam Emitter", MakerText::PaletteGreenBeamEmitter, beamEmitterTiles[0]),
    turning("Orange Beam Emitter", MakerText::PaletteOrangeBeamEmitter, beamEmitterTiles[1]),
    turning("Pink Beam Emitter", MakerText::PalettePinkBeamEmitter, beamEmitterTiles[2]),
    turning("Blue Beam Emitter", MakerText::PaletteBlueBeamEmitter, beamEmitterTiles[3]),
    turning("Yellow Beam Emitter", MakerText::PaletteYellowBeamEmitter, beamEmitterTiles[4]),
    turning("Red Beam Emitter", MakerText::PaletteRedBeamEmitter, beamEmitterTiles[5]),
    groupOf("Beam Emitter Up", MakerText::PaletteBeamEmitterUp, beamEmitterUpTiles),
    groupOf("Beam Emitter Down", MakerText::PaletteBeamEmitterDown, beamEmitterDownTiles),
    turning("Green Crystal Beam Emitter", MakerText::PaletteGreenCrystalBeamEmitter, crystalBeamEmitterTiles[0]),
    turning("Orange Crystal Beam Emitter", MakerText::PaletteOrangeCrystalBeamEmitter, crystalBeamEmitterTiles[1]),
    turning("Pink Crystal Beam Emitter", MakerText::PalettePinkCrystalBeamEmitter, crystalBeamEmitterTiles[2]),
    turning("Blue Crystal Beam Emitter", MakerText::PaletteBlueCrystalBeamEmitter, crystalBeamEmitterTiles[3]),
    turning("Yellow Crystal Beam Emitter", MakerText::PaletteYellowCrystalBeamEmitter, crystalBeamEmitterTiles[4]),
    turning("Red Crystal Beam Emitter", MakerText::PaletteRedCrystalBeamEmitter, crystalBeamEmitterTiles[5]),
    groupOf("Crystal Beam Emitter Up", MakerText::PaletteCrystalBeamEmitterUp, crystalBeamEmitterUpTiles),
    turning("Portal", MakerText::PalettePortal, portalTiles),
    Group { "Button", MakerText::PaletteButton,
        { TileType::ButtonNorth, TileType::ButtonEast, TileType::ButtonSouth, TileType::ButtonWest }, 4, true },
    turning("Lever", MakerText::PaletteLever, { TileType::LeverNorth, TileType::LeverWest }),
    Group { "Lectern", MakerText::PaletteLectern,
        { TileType::LecternNorth, TileType::LecternEast, TileType::LecternSouth, TileType::LecternWest }, 4, true },
    groupOf("Rotator", MakerText::PaletteRotator, { TileType::RotatorClockwise, TileType::RotatorCounterClockwise }),
    turning("Piston", MakerText::PalettePiston, { TileType::PistonNorth, TileType::PistonWest }),
    turning("Rail Straight", MakerText::PaletteRailStraight,
        { TileType::RailStraightNorthSouth, TileType::RailStraightEastWest }),
    turning("Rail Corner", MakerText::PaletteRailCorner,
        { TileType::RailCornerNorthEast, TileType::RailCornerNorthWest }),
    turning("Rail Stop", MakerText::PaletteRailStop,
        { TileType::RailStopNorthSouth, TileType::RailStopEastWest }),
    wardrobeGroup(),
};

[[nodiscard]] inline std::string_view localizedName(const Group& group)
{
    return tr(group.label);
}

[[nodiscard]] constexpr bool isTerrain(TileType tile)
{
    return tileTypeIsGround(tile) || tileTypeIsWall(tile) || tile == TileType::CrumblingFloor ||
        tile == TileType::GrateFloor || tileTypeIsFence(tile);
}

// Where in the list each tile's group is, for the many times a frame that the
// palette asks.
inline constexpr auto groupByTile = [] {
    std::array<uint8_t, tileTypeCount> result {};
    result.fill(static_cast<uint8_t>(groups.size()));
    for (std::size_t index = 0; index < groups.size(); ++index) {
        for (const TileType tile : groups[index].variants())
            result[static_cast<std::size_t>(tile)] = static_cast<uint8_t>(index);
    }
    return result;
}();

[[nodiscard]] constexpr const Group* groupFor(TileType tile)
{
    const auto index = static_cast<std::size_t>(tile);
    return index < tileTypeCount && groupByTile[index] < groups.size() ? &groups[groupByTile[index]] : nullptr;
}

} // namespace sokoban::editorTilePalette
