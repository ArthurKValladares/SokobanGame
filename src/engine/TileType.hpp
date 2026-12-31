#pragma once

#include <cstddef>
#include <cstdint>

namespace sokoban {

enum class TileType : uint8_t {
    Air,
    Ground,
    Wall,
    End,
    PressurePlate,
    Gate,
    // Surface plates that turn whatever stands on them a quarter turn each
    // time their linked pressure plates become fully pressed.
    RotatorClockwise,
    RotatorCounterClockwise,
    // Generic player start in legacy puzzles and the Lorekeeper start in the overworld.
    Player,
    Rogue,
    Knight,
    Thief,
    Witch,
    Bard,
    Rock,
    Ice,
    Water,
    Ladder,
    ConveyorUp,
    ConveyorDown,
    ConveyorRight,
    ConveyorLeft,
    // The mirrors that reflect organic units on Activate, as well as beams.
    // These were the only mirrors before the plain ones existed, which is why
    // they keep the raw ids, the grid symbols 1-4 and the stored names
    // "Mirror ..." that screens, saves and recorded solutions already use.
    MagicMirrorNorthWest,
    MagicMirrorNorthEast,
    MagicMirrorSouthWest,
    MagicMirrorSouthEast,
    Enemy,
    TurretNorth,
    TurretEast,
    TurretSouth,
    TurretWest,
    // A moving platform. It is a solid block on the layer it rests on, so
    // units stand on top of it; each time its linked pressure plates become
    // fully pressed it carries itself and whatever stands on it to the next
    // stop in its authored list of layers (see Puzzle::Elevator).
    Elevator,
    // Minecart track pieces. Each orientation is a tile type so board files
    // stay a compact character grid while all variants share three models.
    RailStraightNorthSouth,
    RailStraightEastWest,
    RailCornerNorthEast,
    RailCornerSouthEast,
    RailCornerSouthWest,
    RailCornerNorthWest,
    RailStopNorthSouth,
    RailStopEastWest,
    // A moving platform authored on top of a Rail Stop (the stop is retained
    // in an @plate record). Units may occupy and ride in the cart's cell.
    Minecart,
    PortalNorth,
    PortalEast,
    PortalSouth,
    PortalWest,
    LockPlate,
    Button,
    ButtonNorth = Button,
    // A rail-mounted barrier that admits carts and their character riders.
    MinecartGate,
    // Fixed reading stand; walking into it opens its authored text.
    Lectern,
    LecternSouth = Lectern,
    // Ground keeps its square collision volume and splat-painted top. These
    // brushes select different compatible faceted cliff-side profiles.
    GroundRock02,
    GroundRock03,
    GroundRock04,
    GroundRock05,
    GroundRock06,
    GroundRock07,
    GroundRock08,
    GroundRock09,
    GroundRock10,
    LecternNorth,
    LecternEast,
    LecternWest,
    WardrobeLorekeeper,
    WardrobeRogue,
    WardrobeKnight,
    WardrobeThief,
    WardrobeWitch,
    WardrobeBard,
    // Stone wall brushes share a solid cell but retain their authored model.
    // The original Wall and '#' remain the first variant for existing puzzles.
    WallStone02,
    WallStone03,
    WallStone04,
    WallStone05,
    WallStone06,
    WallStone07,
    WallStone08,
    // The two cliff styles select modular bodies from neighbouring cliff
    // occupancy and retain the same paintable splat top as ground.
    CliffWall,
    CliffWall02,
    // Edge-mounted buttons face the center of their owning cell. The original
    // Button and 'b' remain the north placement for existing board files.
    ButtonEast,
    ButtonSouth,
    ButtonWest,
    // Edge-mounted levers retain their on/off signal until activated again.
    LeverNorth,
    LeverEast,
    LeverSouth,
    LeverWest,
    // Autonomous pushable platforms. Orientation is both the patrol axis and
    // the initial heading; blocked robots reverse along that same axis.
    RobotNorth,
    RobotEast,
    RobotSouth,
    RobotWest,
    // Pushable floating support; units ride on the layer above the leaf.
    LilyPad,
    // Directional water volumes, on the same layer as ordinary Water.
    StreamUp,
    StreamRight,
    StreamDown,
    StreamLeft,
    // A rounded stone skips across water and can ride a floating lily pad.
    RoundRock,
    // Internal row tokens; board files encode these through @crystal records.
    Crystal,
    SkippingCrystal,
    // Encoded as named @cleric metadata on disk; printable symbols are full.
    Cleric,
    WardrobeCleric,
    Ranger,
    WardrobeRanger,
    Druid,
    WardrobeDruid,
    // Named @gate metadata keeps the on-disk grid printable.
    EnemyGate,
    // Pushable casters of a beam of light. The tile type carries both the
    // beam's color and its authored direction, so neither needs a field in
    // GameState. Board files encode these through @beam records.
    BeamEmitterGreenNorth,
    BeamEmitterGreenEast,
    BeamEmitterGreenSouth,
    BeamEmitterGreenWest,
    // Ordinary mirrors: they turn beams exactly as magic mirrors do and are
    // pushed and rotated like them, but Activate reflects nothing in them.
    // In the same corner order as the magic mirrors. Board files encode
    // these through @mirror records.
    PlainMirrorNorthWest,
    PlainMirrorNorthEast,
    PlainMirrorSouthWest,
    PlainMirrorSouthEast,
    BeamEmitterOrangeNorth,
    BeamEmitterOrangeEast,
    BeamEmitterOrangeSouth,
    BeamEmitterOrangeWest,
    BeamEmitterPinkNorth,
    BeamEmitterPinkEast,
    BeamEmitterPinkSouth,
    BeamEmitterPinkWest,
    BeamEmitterBlueNorth,
    BeamEmitterBlueEast,
    BeamEmitterBlueSouth,
    BeamEmitterBlueWest,
    BeamEmitterYellowNorth,
    BeamEmitterYellowEast,
    BeamEmitterYellowSouth,
    BeamEmitterYellowWest,
    BeamEmitterRedNorth,
    BeamEmitterRedEast,
    BeamEmitterRedSouth,
    BeamEmitterRedWest,
    // Beam-power puzzle pieces. Gems are non-organic pushable units;
    // receivers are floor plates whose occupancy is checked globally.
    Gem,
    GemReceiver,
    Engineer,
    WardrobeEngineer,
    PowerupForcePush,
    PowerupRotator,
    // Edge brushes are stored in @fence records, independent of the grid.
    FenceNorth,
    FenceEast,
    FenceSouth,
    FenceWest,
    // Supports a unit until it moves off, then becomes air.
    CrumblingFloor,
    // Fixed, linked actuators. The head extends into the neighbouring cell.
    PistonNorth,
    PistonEast,
    PistonSouth,
    PistonWest,
    // Clipped topiary hedge blocks: solid walls with their own leafy model.
    // Each brush keeps its authored block, like the stone wall versions.
    HedgeWall,
    HedgeWall02,
    HedgeWall03,
    HedgeWall04,
    // Wind-carved layered sandstone walls that join like the hedge walls.
    SandstoneWall,
    SandstoneWall02,
    SandstoneWall03,
    SandstoneWall04,
    // Packed hexagonal basalt columns that join like the hedge walls.
    BasaltWall,
    BasaltWall02,
    BasaltWall03,
    BasaltWall04,
    // Crumbling mossy limestone ruins that join like the hedge walls.
    MossyRuinWall,
    MossyRuinWall02,
    MossyRuinWall03,
    MossyRuinWall04,
    // Sharpened log stockade that joins like the hedge walls.
    LogPalisadeWall,
    LogPalisadeWall02,
    LogPalisadeWall03,
    LogPalisadeWall04,
    // Plastered adobe that joins like the hedge walls.
    AdobeWall,
    AdobeWall02,
    AdobeWall03,
    AdobeWall04,
    // Joins like the hedge walls.
    StackedSlateWall,
    StackedSlateWall02,
    StackedSlateWall03,
    StackedSlateWall04,
    // Joins like the hedge walls.
    IceBlockWall,
    IceBlockWall02,
    IceBlockWall03,
    IceBlockWall04,
    // Joins like the hedge walls.
    PackedSnowWall,
    PackedSnowWall02,
    PackedSnowWall03,
    PackedSnowWall04,
    // Vertical mirrors: one face looks to the side in the name, the other up or
    // down. In everything else they are the magic and plain mirrors above, and
    // the four families are in the same order. Board files encode these
    // through @mirror records.
    MagicMirrorUpNorth,
    MagicMirrorUpEast,
    MagicMirrorUpSouth,
    MagicMirrorUpWest,
    MagicMirrorDownNorth,
    MagicMirrorDownEast,
    MagicMirrorDownSouth,
    MagicMirrorDownWest,
    PlainMirrorUpNorth,
    PlainMirrorUpEast,
    PlainMirrorUpSouth,
    PlainMirrorUpWest,
    PlainMirrorDownNorth,
    PlainMirrorDownEast,
    PlainMirrorDownSouth,
    PlainMirrorDownWest,
    // A floor of bars. It carries units as ground does, and lets light and
    // reflections through in every direction.
    GrateFloor,
    // A piston whose head goes up into the cell above it. It has no direction
    // to turn to.
    PistonUp,
    // What a Druid makes of a crystal. Nothing moves it, and it never falls.
    Tree,
    // A lamp on its back, in the order of BeamColor. Encoded as named @beam
    // records with `"facing":"up"`.
    BeamEmitterGreenUp,
    BeamEmitterOrangeUp,
    BeamEmitterPinkUp,
    BeamEmitterBlueUp,
    BeamEmitterYellowUp,
    BeamEmitterRedUp,
    // The same lamps in a frame of crystal, which makes them organic. Encoded as
    // the others, with `"crystal":true`.
    CrystalBeamEmitterGreenNorth,
    CrystalBeamEmitterGreenEast,
    CrystalBeamEmitterGreenSouth,
    CrystalBeamEmitterGreenWest,
    CrystalBeamEmitterOrangeNorth,
    CrystalBeamEmitterOrangeEast,
    CrystalBeamEmitterOrangeSouth,
    CrystalBeamEmitterOrangeWest,
    CrystalBeamEmitterPinkNorth,
    CrystalBeamEmitterPinkEast,
    CrystalBeamEmitterPinkSouth,
    CrystalBeamEmitterPinkWest,
    CrystalBeamEmitterBlueNorth,
    CrystalBeamEmitterBlueEast,
    CrystalBeamEmitterBlueSouth,
    CrystalBeamEmitterBlueWest,
    CrystalBeamEmitterYellowNorth,
    CrystalBeamEmitterYellowEast,
    CrystalBeamEmitterYellowSouth,
    CrystalBeamEmitterYellowWest,
    CrystalBeamEmitterRedNorth,
    CrystalBeamEmitterRedEast,
    CrystalBeamEmitterRedSouth,
    CrystalBeamEmitterRedWest,
    CrystalBeamEmitterGreenUp,
    CrystalBeamEmitterOrangeUp,
    CrystalBeamEmitterPinkUp,
    CrystalBeamEmitterBlueUp,
    CrystalBeamEmitterYellowUp,
    CrystalBeamEmitterRedUp,
    // A lamp on its face, with `"facing":"down"` in its record. There is none in
    // crystal: the characters that a tile can have are nearly used up.
    BeamEmitterGreenDown,
    BeamEmitterOrangeDown,
    BeamEmitterPinkDown,
    BeamEmitterBlueDown,
    BeamEmitterYellowDown,
    BeamEmitterRedDown,
    // Grants Prism, as the other two powerups grant theirs.
    PowerupPrism,
    // A magic mirror in a frame of crystal: organic, so that other magic mirrors
    // reflect it as well. Encoded as named @mirror records of kind "crystal".
    CrystalMagicMirrorNorthWest,
    CrystalMagicMirrorNorthEast,
    CrystalMagicMirrorSouthWest,
    CrystalMagicMirrorSouthEast,
    Count,
};

inline constexpr auto tileTypeCount = static_cast<std::size_t>(TileType::Count);

// Wall families whose same-height neighbours join into one continuous body.
enum class JoinedWall : uint8_t {
    None,
    Hedge,
    Sandstone,
    Basalt,
    MossyRuin,
    LogPalisade,
    Adobe,
    StackedSlate,
    IceBlock,
    PackedSnow,
};
inline constexpr auto joinedWallFamilyCount = static_cast<std::size_t>(JoinedWall::PackedSnow);

} // namespace sokoban
