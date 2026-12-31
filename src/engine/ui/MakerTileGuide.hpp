#pragma once

#include "engine/EditorTilePalette.hpp"
#include "engine/text/MakerGuideText.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <array>
#include <string_view>

namespace sokoban::makerTileGuide {

struct Entry {
    std::string_view description;
    std::string_view placementHint;
    std::string_view aliases;
};

// In the order of JoinedWall.
struct JoinedWallEntry {
    MakerGuideText description;
    MakerGuideText placement;
    std::string_view aliases;
};
inline constexpr std::array<JoinedWallEntry, joinedWallFamilyCount> joinedWalls {{
    { MakerGuideText::HedgeWallDescription, MakerGuideText::HedgeWallPlacement,
      "obstacle barrier topiary garden bush shrub" },
    { MakerGuideText::SandstoneWallDescription, MakerGuideText::SandstoneWallPlacement,
      "obstacle barrier desert rock mesa canyon" },
    { MakerGuideText::BasaltWallDescription, MakerGuideText::BasaltWallPlacement,
      "obstacle barrier volcanic lava hexagon columns" },
    { MakerGuideText::MossyRuinWallDescription, MakerGuideText::MossyRuinWallPlacement,
      "obstacle barrier ruins ancient temple moss limestone stone blocks" },
    { MakerGuideText::LogPalisadeWallDescription, MakerGuideText::LogPalisadeWallPlacement,
      "obstacle barrier stockade fort timber logs wood stakes rope" },
    { MakerGuideText::AdobeWallDescription, MakerGuideText::AdobeWallPlacement,
      "obstacle barrier desert pueblo mud brick clay plaster vigas" },
    { MakerGuideText::StackedSlateWallDescription, MakerGuideText::StackedSlateWallPlacement,
      "obstacle barrier slate stone slabs layered dry stone blue grey mountain" },
    { MakerGuideText::IceBlockWallDescription, MakerGuideText::IceBlockWallPlacement,
      "obstacle barrier ice frozen winter cold glacier blocks frost" },
    { MakerGuideText::PackedSnowWallDescription, MakerGuideText::PackedSnowWallPlacement,
      "obstacle barrier snow winter igloo blocks cold fort" },
}};

[[nodiscard]] inline std::string_view puzzleSelectorName()
{
    return tr(MakerGuideText::PuzzleSelector);
}

[[nodiscard]] inline Entry puzzleSelector()
{
    return { tr(MakerGuideText::PuzzleSelectorDescription),
             tr(MakerGuideText::PuzzleSelectorPlacement),
             "overworld flag puzzle destination link entrance unlock" };
}

[[nodiscard]] inline std::string_view name(
    TileType tile,
    bool overworld = false)
{
    if (overworld && tile == TileType::Player)
        return characterLocalizedName(CharacterType::Lorekeeper);
    if (tile == TileType::PressurePlate)
        return tr(MakerGuideText::PressurePlate);
    if (const auto* group = editorTilePalette::groupFor(tile);
        group && group->rotationOnly) {
        return editorTilePalette::localizedName(*group);
    }
    return tileTypeLocalizedName(tile);
}

// The name for all the variants of a tile, which the tile filter and the tile
// usage graph count as one.
[[nodiscard]] inline std::string_view familyName(TileType tile)
{
    if (tile == TileType::RotatorClockwise) return tr(MakerText::RotatorPlate);
    if (const auto* group = editorTilePalette::groupFor(tile))
        return editorTilePalette::localizedName(*group);
    return name(tile);
}

// Multiple fences can share a cell. Identify the precise edge the brush
// targets while keeping one Fence entry in the palette.
[[nodiscard]] inline std::string_view brushName(TileType tile, bool overworld = false)
{
    return tileTypeIsFence(tile) ? tileTypeLocalizedName(tile) : name(tile, overworld);
}

[[nodiscard]] inline Entry forTile(TileType tile, bool overworld = false)
{
    if (overworld && tile == TileType::Player) {
        return { tr(MakerGuideText::OverworldStartDescription),
                 tr(MakerGuideText::OverworldStartPlacement),
                 "player hero spawn entrance" };
    }
    if (const auto* group = editorTilePalette::groupFor(tile);
        group && group->rotationOnly) {
        tile = group->variants().front();
    }
    if (beamEmitterUpTiles.contains(tile)) tile = beamEmitterUpTiles.first;
    if (beamEmitterDownTiles.contains(tile)) tile = beamEmitterDownTiles.first;
    if (tileTypeIsCrystalBeamEmitter(tile)) {
        return { tr(MakerGuideText::CrystalBeamEmitterDescription),
                 tr(MakerGuideText::CrystalBeamEmitterPlacement),
                 "light ray beamcaster lantern organic bard mirror" };
    }
    if (tileTypeIsGround(tile)) {
        return { tr(MakerGuideText::GroundDescription),
                 tr(MakerGuideText::GroundPlacement),
                 "terrain base platform" };
    }
    if (tileTypeIsCliffWall(tile)) {
        return { tr(MakerGuideText::CliffWallDescription),
                 tr(MakerGuideText::CliffWallPlacement),
                 "terrain ledge cliffside elevation" };
    }
    if (const auto family = joinedWallFor(tile); family != JoinedWall::None) {
        const auto& wall = joinedWalls[static_cast<std::size_t>(family) - 1];
        return { tr(wall.description), tr(wall.placement), wall.aliases };
    }
    if (tileTypeIsWall(tile)) {
        return { tr(MakerGuideText::WallDescription),
                 tr(MakerGuideText::WallPlacement),
                 "obstacle barrier stone" };
    }
    if (tileTypeIsWardrobe(tile)) {
        return { tr(MakerGuideText::WardrobeDescription),
                 tr(MakerGuideText::WardrobePlacement),
                 "costume class transform switch hero" };
    }

    const std::string_view heroStart = tr(MakerGuideText::HeroStartPlacement);
    switch (tile) {
    case TileType::Air:
        return { tr(MakerGuideText::AirDescription),
                 tr(MakerGuideText::AirPlacement),
                 "erase remove void" };
    case TileType::CrumblingFloor:
        return { tr(MakerGuideText::CrumblingFloorDescription),
                 tr(MakerGuideText::CrumblingFloorPlacement),
                 "cracked fragile breakable collapsing platform bridge" };
    case TileType::GrateFloor:
        return { tr(MakerGuideText::GrateFloorDescription),
                 tr(MakerGuideText::GrateFloorPlacement),
                 "grating grid bars metal lattice see through light platform bridge" };
    case TileType::End:
        return { tr(MakerGuideText::EndDescription),
                 tr(MakerGuideText::EndPlacement),
                 "exit finish win target objective" };
    case TileType::Player:
    case TileType::Rogue:
        return { tr(MakerGuideText::RogueDescription),
                 heroStart,
                 "paladin player rogue start spawn" };
    case TileType::Knight:
        return { tr(MakerGuideText::KnightDescription),
                 tr(MakerGuideText::KnightPlacement),
                 "heavy strength shove player start spawn" };
    case TileType::Thief:
        return { tr(MakerGuideText::ThiefDescription),
                 tr(MakerGuideText::ThiefPlacement),
                 "drag player start spawn" };
    case TileType::Witch:
        return { tr(MakerGuideText::WitchDescription),
                 tr(MakerGuideText::WitchPlacement),
                 "teleport spell exchange player start spawn" };
    case TileType::Bard:
        return { tr(MakerGuideText::BardDescription),
                 tr(MakerGuideText::BardPlacement),
                 "music aura player start spawn" };
    case TileType::Cleric:
        return { tr(MakerGuideText::ClericDescription),
                 tr(MakerGuideText::ClericPlacement),
                 "healer shield immunity protection aura player start spawn" };
    case TileType::Ranger:
        return { tr(MakerGuideText::RangerDescription),
                 heroStart,
                 "player start spawn" };
    case TileType::Druid:
        return { tr(MakerGuideText::DruidDescription),
                 tr(MakerGuideText::DruidPlacement),
                 "crystallize transform petrify player start spawn" };
    case TileType::Engineer:
        return { tr(MakerGuideText::EngineerDescription),
                 tr(MakerGuideText::EngineerPlacement),
                 "carry collect pickup gemstone jewel player start spawn" };
    case TileType::Rock:
        return { tr(MakerGuideText::RockDescription),
                 tr(MakerGuideText::RockPlacement),
                 "box crate boulder weight sokoban synchronized" };
    case TileType::RoundRock:
        return { tr(MakerGuideText::RoundRockDescription),
                 tr(MakerGuideText::RoundRockPlacement),
                 "boulder rolling skipping stone" };
    case TileType::Crystal:
        return { tr(MakerGuideText::CrystalDescription),
                 tr(MakerGuideText::CrystalPlacement),
                 "crystal rock block" };
    case TileType::Tree:
        return { tr(MakerGuideText::TreeDescription),
                 tr(MakerGuideText::TreePlacement),
                 "wood forest druid grow organic block" };
    case TileType::BeamEmitterGreenUp:
        return { tr(MakerGuideText::BeamEmitterUpDescription),
                 tr(MakerGuideText::BeamEmitterUpPlacement),
                 "light ray beamcaster lantern vertical upward ceiling" };
    case TileType::BeamEmitterGreenDown:
        return { tr(MakerGuideText::BeamEmitterDownDescription),
                 tr(MakerGuideText::BeamEmitterDownPlacement),
                 "light ray beamcaster lantern vertical downward floor" };
    case TileType::Gem:
        return { tr(MakerGuideText::GemDescription),
                 tr(MakerGuideText::GemPlacement),
                 "jewel gemstone sapphire blue receiver socket slot power" };
    case TileType::PowerupForcePush:
        return {
            tr(MakerGuideText::PowerupForcePushDescription),
            tr(MakerGuideText::PowerupForcePushPlacement),
            "powerup pickup collect sword force push launch shove upgrade"
        };
    case TileType::PowerupRotator:
        return {
            tr(MakerGuideText::PowerupRotatorDescription),
            tr(MakerGuideText::PowerupRotatorPlacement),
            "powerup pickup collect beam emitter rotate aim turn light upgrade"
        };
    case TileType::PowerupPrism:
        return {
            tr(MakerGuideText::PowerupPrismDescription),
            tr(MakerGuideText::PowerupPrismPlacement),
            "powerup pickup collect beam emitter color paint light upgrade"
        };
    case TileType::SkippingCrystal:
        return { tr(MakerGuideText::SkippingCrystalDescription),
                 tr(MakerGuideText::SkippingCrystalPlacement),
                 "crystal round rock stepping stone" };
    case TileType::Water:
        return { tr(MakerGuideText::WaterDescription),
                 tr(MakerGuideText::WaterPlacement),
                 "pool river lake hazard drown" };
    case TileType::StreamUp:
        return { tr(MakerGuideText::StreamUpDescription),
                 tr(MakerGuideText::StreamUpPlacement),
                 "current river drift flow" };
    case TileType::LilyPad:
        return { tr(MakerGuideText::LilyPadDescription),
                 tr(MakerGuideText::LilyPadPlacement),
                 "leaf raft float ferry platform" };
    case TileType::Ladder:
        return { tr(MakerGuideText::LadderDescription),
                 tr(MakerGuideText::LadderPlacement),
                 "stairs vertical ramp climb" };
    case TileType::FenceNorth:
        return { tr(MakerGuideText::FenceDescription),
                 tr(MakerGuideText::FencePlacement),
                 "barrier side border bars fences" };
    case TileType::Ice:
        return { tr(MakerGuideText::IceDescription),
                 tr(MakerGuideText::IcePlacement),
                 "slippery frozen momentum" };
    case TileType::PlainMirrorNorthWest:
        return { tr(MakerGuideText::PlainMirrorNorthWestDescription),
                 tr(MakerGuideText::PlainMirrorNorthWestPlacement),
                 "reflection reflect light ray beam bounce turn glass" };
    case TileType::MagicMirrorNorthWest:
        return { tr(MakerGuideText::MagicMirrorNorthWestDescription),
                 tr(MakerGuideText::MagicMirrorNorthWestPlacement),
                 "reflection clone copy duplicate swap enchanted beam light" };
    case TileType::CrystalMagicMirrorNorthWest:
        return { tr(MakerGuideText::CrystalMagicMirrorNorthWestDescription),
                 tr(MakerGuideText::MagicMirrorNorthWestPlacement),
                 "reflection clone copy duplicate swap enchanted beam light organic" };
    case TileType::PlainMirrorUpNorth:
        return { tr(MakerGuideText::MirrorUpDescription),
                 tr(MakerGuideText::MirrorUpPlacement),
                 "vertical reflection reflect light ray beam bounce turn glass upward ceiling" };
    case TileType::PlainMirrorDownNorth:
        return { tr(MakerGuideText::MirrorDownDescription),
                 tr(MakerGuideText::MirrorUpPlacement),
                 "vertical reflection reflect light ray beam bounce turn glass downward floor" };
    case TileType::MagicMirrorUpNorth:
        return { tr(MakerGuideText::MagicMirrorUpDescription),
                 tr(MakerGuideText::MagicMirrorUpPlacement),
                 "vertical reflection clone copy duplicate swap enchanted beam light upward ceiling" };
    case TileType::MagicMirrorDownNorth:
        return { tr(MakerGuideText::MagicMirrorDownDescription),
                 tr(MakerGuideText::MagicMirrorUpPlacement),
                 "vertical reflection clone copy duplicate swap enchanted beam light downward floor" };
    case TileType::RobotNorth:
        return { tr(MakerGuideText::RobotDescription),
                 tr(MakerGuideText::RobotPlacement),
                 "patrol rover moving platform rider" };
    case TileType::Enemy:
        return { tr(MakerGuideText::EnemyDescription),
                 tr(MakerGuideText::EnemyPlacement),
                 "guard monster hazard combat" };
    case TileType::PressurePlate:
        return { tr(MakerGuideText::PressurePlateDescription),
                 tr(MakerGuideText::PressurePlatePlacement),
                 "weight switch trigger sensor pressure" };
    case TileType::GemReceiver:
        return { tr(MakerGuideText::GemReceiverDescription),
                 tr(MakerGuideText::GemReceiverPlacement),
                 "gem slot socket jewel receptacle beam power activator" };
    case TileType::Gate:
        return { tr(MakerGuideText::GateDescription),
                 tr(MakerGuideText::GatePlacement),
                 "door bridge trapdoor switch barrier" };
    case TileType::EnemyGate:
        return { tr(MakerGuideText::EnemyGateDescription),
                 tr(MakerGuideText::EnemyGatePlacement),
                 "door barrier combat clear defeat" };
    case TileType::LockPlate:
        return { tr(MakerGuideText::LockPlateDescription),
                 tr(MakerGuideText::LockPlatePlacement),
                 "freeze trap stop hold immobilize" };
    case TileType::PistonNorth:
        return { tr(MakerGuideText::PistonDescription),
                 tr(MakerGuideText::PistonPlacement),
                 "ram actuator push extend retract mechanical" };
    case TileType::PistonUp:
        return { tr(MakerGuideText::PistonUpDescription),
                 tr(MakerGuideText::PistonUpPlacement),
                 "ram actuator push extend retract mechanical vertical raise lift jump" };
    case TileType::ButtonNorth:
        return { tr(MakerGuideText::ButtonDescription),
                 tr(MakerGuideText::ButtonPlacement),
                 "switch pulse trigger interact" };
    case TileType::LeverNorth:
        return { tr(MakerGuideText::LeverDescription),
                 tr(MakerGuideText::ButtonPlacement),
                 "switch toggle trigger interact" };
    case TileType::ConveyorUp:
        return { tr(MakerGuideText::ConveyorUpDescription),
                 tr(MakerGuideText::ConveyorUpPlacement),
                 "belt automatic motion transport" };
    case TileType::RotatorClockwise:
        return { tr(MakerGuideText::RotatorClockwiseDescription),
                 tr(MakerGuideText::RotatorClockwisePlacement),
                 "rotate turn spin pivot cog" };
    case TileType::RotatorCounterClockwise:
        return { tr(MakerGuideText::RotatorCounterClockwiseDescription),
                 tr(MakerGuideText::RotatorClockwisePlacement),
                 "rotate turn spin pivot cog" };
    case TileType::Elevator:
        return { tr(MakerGuideText::ElevatorDescription),
                 tr(MakerGuideText::ElevatorPlacement),
                 "lift platform moving vertical stops" };
    case TileType::PortalNorth:
        return { tr(MakerGuideText::PortalDescription),
                 tr(MakerGuideText::PortalPlacement),
                 "warp teleport doorway transport pair" };
    case TileType::TurretNorth:
        return { tr(MakerGuideText::TurretDescription),
                 tr(MakerGuideText::TurretPlacement),
                 "laser hazard gun shoot cannon" };
    case TileType::BeamEmitterGreenNorth:
        return { tr(MakerGuideText::BeamEmitterGreenDescription),
                 tr(MakerGuideText::BeamEmitterGreenPlacement),
                 "light ray beamcaster lantern phase ghost" };
    case TileType::BeamEmitterOrangeNorth:
        return {
            tr(MakerGuideText::BeamEmitterOrangeDescription),
            tr(MakerGuideText::BeamEmitterOrangePlacement),
            "light ray beamcaster lantern orange distance stride teleport"
        };
    case TileType::BeamEmitterPinkNorth:
        return {
            tr(MakerGuideText::BeamEmitterPinkDescription),
            tr(MakerGuideText::BeamEmitterPinkPlacement),
            "light ray beamcaster lantern pink purple magenta endpoint teleport"
        };
    case TileType::BeamEmitterBlueNorth:
        return {
            tr(MakerGuideText::BeamEmitterBlueDescription),
            tr(MakerGuideText::BeamEmitterBluePlacement),
            "light ray beamcaster lantern blue cyan aqua push strength power"
        };
    case TileType::BeamEmitterYellowNorth:
        return {
            tr(MakerGuideText::BeamEmitterYellowDescription),
            tr(MakerGuideText::BeamEmitterYellowPlacement),
            "light ray beamcaster lantern yellow gold break smash shatter stone"
        };
    case TileType::BeamEmitterRedNorth:
        return {
            tr(MakerGuideText::BeamEmitterRedDescription),
            tr(MakerGuideText::BeamEmitterRedPlacement),
            "light ray beamcaster lantern red crimson unlock gate key open"
        };
    case TileType::RailStraightNorthSouth:
        return { tr(MakerGuideText::RailStraightDescription),
                 tr(MakerGuideText::RailStraightPlacement),
                 "train railway rails track straight" };
    case TileType::RailCornerNorthEast:
        return { tr(MakerGuideText::RailCornerDescription),
                 tr(MakerGuideText::RailCornerPlacement),
                 "train railway rails track bend curve" };
    case TileType::RailStopNorthSouth:
        return { tr(MakerGuideText::RailStopDescription),
                 tr(MakerGuideText::RailStopPlacement),
                 "train railway rails track station" };
    case TileType::Minecart:
        return { tr(MakerGuideText::MinecartDescription),
                 tr(MakerGuideText::MinecartPlacement),
                 "train wagon railway rails track cart" };
    case TileType::MinecartGate:
        return { tr(MakerGuideText::MinecartGateDescription),
                 tr(MakerGuideText::MinecartGatePlacement),
                 "train railway rails track barrier crossing" };
    case TileType::LecternNorth:
        return { tr(MakerGuideText::LecternDescription),
                 tr(MakerGuideText::LecternPlacement),
                 "book sign text message instructions" };
    default:
        return {};
    }
}

[[nodiscard]] inline bool matches(
    TileType tile,
    std::string_view group,
    std::string_view query,
    bool overworld = false)
{
    const Entry entry = forTile(tile, overworld);
    const std::array fields { brushName(tile, overworld),
                              group,
                              entry.description,
                              entry.placementHint,
                              entry.aliases };
    return matchesSearchTerms(fields, query);
}

} // namespace sokoban::makerTileGuide
