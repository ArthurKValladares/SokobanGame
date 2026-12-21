#pragma once

#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <span>
#include <string_view>

namespace sokoban::editorTilePalette {

// Only the palette is grouped. Brushes and board files still use the exact
// variant tile type chosen in the picker or with the eyedropper.
struct Group {
    std::string_view name;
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
        for (TileType variant : variants()) {
            if (variant == tile) {
                return true;
            }
        }
        return false;
    }
};

[[nodiscard]] constexpr Group wardrobeGroup()
{
    Group group { "Wardrobe", {}, characterRoster.size() };
    std::ranges::transform(characterRoster, group.tiles.begin(), &CharacterDefinition::wardrobeTile);
    return group;
}

inline constexpr std::array<Group, 35> groups {{
    { "Ground", { TileType::Ground, TileType::GroundRock02,
                  TileType::GroundRock03, TileType::GroundRock04,
                  TileType::GroundRock05, TileType::GroundRock06,
                  TileType::GroundRock07, TileType::GroundRock08,
                  TileType::GroundRock09, TileType::GroundRock10 }, 10 },
    { "Wall", { TileType::Wall, TileType::WallStone02,
                TileType::WallStone03, TileType::WallStone04,
                TileType::WallStone05, TileType::WallStone06,
                TileType::WallStone07, TileType::WallStone08 }, wallStoneVariantCount },
    { "Cliff Wall", { TileType::CliffWall, TileType::CliffWall02 }, cliffWallVariantCount },
    { "Hedge Wall", { TileType::HedgeWall, TileType::HedgeWall02,
                      TileType::HedgeWall03, TileType::HedgeWall04 }, hedgeWallVariantCount },
    { "Sandstone Wall", { TileType::SandstoneWall, TileType::SandstoneWall02,
                          TileType::SandstoneWall03, TileType::SandstoneWall04 },
      sandstoneWallVariantCount },
    { "Basalt Wall", { TileType::BasaltWall, TileType::BasaltWall02,
                       TileType::BasaltWall03, TileType::BasaltWall04 },
      basaltWallVariantCount },
    { "Mossy Ruin Wall", { TileType::MossyRuinWall, TileType::MossyRuinWall02,
                           TileType::MossyRuinWall03, TileType::MossyRuinWall04 },
      mossyRuinWallVariantCount },
    { "Log Palisade Wall", { TileType::LogPalisadeWall, TileType::LogPalisadeWall02,
                             TileType::LogPalisadeWall03, TileType::LogPalisadeWall04 },
      logPalisadeWallVariantCount },
    { "Adobe Wall", { TileType::AdobeWall, TileType::AdobeWall02,
                      TileType::AdobeWall03, TileType::AdobeWall04 },
      adobeWallVariantCount },
    { "Stacked Slate Wall", { TileType::StackedSlateWall, TileType::StackedSlateWall02,
      TileType::StackedSlateWall03, TileType::StackedSlateWall04 },
      stackedSlateWallVariantCount },
    { "Ice Block Wall", { TileType::IceBlockWall, TileType::IceBlockWall02,
      TileType::IceBlockWall03, TileType::IceBlockWall04 },
      iceBlockWallVariantCount },
    { "Packed Snow Wall", { TileType::PackedSnowWall, TileType::PackedSnowWall02,
      TileType::PackedSnowWall03, TileType::PackedSnowWall04 },
      packedSnowWallVariantCount },
    { "Fence", { TileType::FenceNorth, TileType::FenceEast,
                 TileType::FenceSouth, TileType::FenceWest }, 4, true },
    { "Conveyor", { TileType::ConveyorUp, TileType::ConveyorRight,
                    TileType::ConveyorDown, TileType::ConveyorLeft }, 4, true },
    { "Water Stream", { TileType::StreamUp, TileType::StreamRight,
                        TileType::StreamDown, TileType::StreamLeft }, 4, true },
    { "Mirror", { TileType::PlainMirrorNorthWest, TileType::PlainMirrorNorthEast,
                  TileType::PlainMirrorSouthWest, TileType::PlainMirrorSouthEast }, 4, true },
    { "Magic Mirror", { TileType::MagicMirrorNorthWest,
                        TileType::MagicMirrorNorthEast,
                        TileType::MagicMirrorSouthWest,
                        TileType::MagicMirrorSouthEast }, 4, true },
    { "Turret", { TileType::TurretNorth, TileType::TurretEast,
                  TileType::TurretSouth, TileType::TurretWest }, 4, true },
    { "Robot", { TileType::RobotNorth, TileType::RobotEast,
                  TileType::RobotSouth, TileType::RobotWest }, 4, true },
    { "Green Beam Emitter", { TileType::BeamEmitterGreenNorth,
                              TileType::BeamEmitterGreenEast,
                              TileType::BeamEmitterGreenSouth,
                              TileType::BeamEmitterGreenWest }, 4, true },
    { "Orange Beam Emitter", { TileType::BeamEmitterOrangeNorth,
                               TileType::BeamEmitterOrangeEast,
                               TileType::BeamEmitterOrangeSouth,
                               TileType::BeamEmitterOrangeWest }, 4, true },
    { "Pink Beam Emitter", { TileType::BeamEmitterPinkNorth,
                             TileType::BeamEmitterPinkEast,
                             TileType::BeamEmitterPinkSouth,
                             TileType::BeamEmitterPinkWest }, 4, true },
    { "Blue Beam Emitter", { TileType::BeamEmitterBlueNorth,
                             TileType::BeamEmitterBlueEast,
                             TileType::BeamEmitterBlueSouth,
                             TileType::BeamEmitterBlueWest }, 4, true },
    { "Yellow Beam Emitter", { TileType::BeamEmitterYellowNorth,
                               TileType::BeamEmitterYellowEast,
                               TileType::BeamEmitterYellowSouth,
                               TileType::BeamEmitterYellowWest }, 4, true },
    { "Red Beam Emitter", { TileType::BeamEmitterRedNorth,
                            TileType::BeamEmitterRedEast,
                            TileType::BeamEmitterRedSouth,
                            TileType::BeamEmitterRedWest }, 4, true },
    { "Portal", { TileType::PortalNorth, TileType::PortalEast,
                  TileType::PortalSouth, TileType::PortalWest }, 4, true },
    { "Button", { TileType::ButtonNorth, TileType::ButtonEast,
                  TileType::ButtonSouth, TileType::ButtonWest }, 4, true },
    { "Lever", { TileType::LeverNorth, TileType::LeverEast,
                 TileType::LeverSouth, TileType::LeverWest }, 4, true },
    { "Lectern", { TileType::LecternNorth, TileType::LecternEast,
                   TileType::LecternSouth, TileType::LecternWest }, 4, true },
    { "Rotator", { TileType::RotatorClockwise,
                   TileType::RotatorCounterClockwise }, 2 },
    { "Piston", { TileType::PistonNorth, TileType::PistonEast,
                  TileType::PistonSouth, TileType::PistonWest }, 4, true },
    { "Rail Straight", { TileType::RailStraightNorthSouth,
                         TileType::RailStraightEastWest }, 2, true },
    { "Rail Corner", { TileType::RailCornerNorthEast,
                       TileType::RailCornerSouthEast,
                       TileType::RailCornerSouthWest,
                       TileType::RailCornerNorthWest }, 4, true },
    { "Rail Stop", { TileType::RailStopNorthSouth,
                     TileType::RailStopEastWest }, 2, true },
    wardrobeGroup(),
}};

// A group's name also identifies it to tools and tests, so it stays English.
// These are the names the Maker shows, in the order of the groups above.
inline constexpr std::array<MakerText, groups.size()> groupLabels {
    MakerText::PaletteGround,
    MakerText::PaletteWall,
    MakerText::PaletteCliffWall,
    MakerText::PaletteHedgeWall,
    MakerText::PaletteSandstoneWall,
    MakerText::PaletteBasaltWall,
    MakerText::PaletteMossyRuinWall,
    MakerText::PaletteLogPalisadeWall,
    MakerText::PaletteAdobeWall,
    MakerText::PaletteStackedSlateWall,
    MakerText::PaletteIceBlockWall,
    MakerText::PalettePackedSnowWall,
    MakerText::PaletteFence,
    MakerText::PaletteConveyor,
    MakerText::PaletteWaterStream,
    MakerText::PaletteMirror,
    MakerText::PaletteMagicMirror,
    MakerText::PaletteTurret,
    MakerText::PaletteRobot,
    MakerText::PaletteGreenBeamEmitter,
    MakerText::PaletteOrangeBeamEmitter,
    MakerText::PalettePinkBeamEmitter,
    MakerText::PaletteBlueBeamEmitter,
    MakerText::PaletteYellowBeamEmitter,
    MakerText::PaletteRedBeamEmitter,
    MakerText::PalettePortal,
    MakerText::PaletteButton,
    MakerText::PaletteLever,
    MakerText::PaletteLectern,
    MakerText::PaletteRotator,
    MakerText::PalettePiston,
    MakerText::PaletteRailStraight,
    MakerText::PaletteRailCorner,
    MakerText::PaletteRailStop,
    MakerText::PaletteWardrobe,
};

[[nodiscard]] inline std::string_view localizedName(const Group& group)
{
    const Group* first = groups.data();
    const std::less<const Group*> before;
    if (before(&group, first) || !before(&group, first + groups.size())) {
        return group.name;
    }
    return tr(groupLabels[static_cast<std::size_t>(&group - first)]);
}

[[nodiscard]] constexpr bool isTerrain(TileType tile)
{
    return tileTypeIsGround(tile) || tileTypeIsWall(tile) || tile == TileType::CrumblingFloor ||
        tileTypeIsFence(tile) || tile == TileType::Decorative;
}

[[nodiscard]] constexpr const Group* groupFor(TileType tile)
{
    for (const Group& group : groups) {
        if (group.contains(tile)) {
            return &group;
        }
    }
    return nullptr;
}

} // namespace sokoban::editorTilePalette
