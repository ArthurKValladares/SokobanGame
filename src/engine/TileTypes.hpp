#pragma once

#include "engine/BeamColor.hpp"
#include "engine/Character.hpp"
#include "engine/Math.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <cstdint>

namespace sokoban {

// Tile types one after another that differ in a single way: their direction,
// their color or their stones.
struct TileRun {
    TileType first;
    TileType last;

    [[nodiscard]] constexpr bool contains(TileType tile) const { return tile >= first && tile <= last; }
    // How far into the run a tile is.
    [[nodiscard]] constexpr uint32_t indexOf(TileType tile) const
    {
        return static_cast<uint32_t>(tile) - static_cast<uint32_t>(first);
    }
    [[nodiscard]] constexpr TileType operator[](std::size_t index) const
    {
        return static_cast<TileType>(static_cast<std::size_t>(first) + index);
    }
};

[[nodiscard]] constexpr bool tileTypeIsPiston(TileType tile)
{
    return tile == TileType::PistonUp || TileRun { TileType::PistonNorth, TileType::PistonWest }.contains(tile);
}

// The emitters of each color, in the order of BeamColor. Each run turns
// clockwise from north, the direction that its beam is cast in.
inline constexpr std::array beamEmitterTiles {
    TileRun { TileType::BeamEmitterGreenNorth, TileType::BeamEmitterGreenWest },
    TileRun { TileType::BeamEmitterOrangeNorth, TileType::BeamEmitterOrangeWest },
    TileRun { TileType::BeamEmitterPinkNorth, TileType::BeamEmitterPinkWest },
    TileRun { TileType::BeamEmitterBlueNorth, TileType::BeamEmitterBlueWest },
    TileRun { TileType::BeamEmitterYellowNorth, TileType::BeamEmitterYellowWest },
    TileRun { TileType::BeamEmitterRedNorth, TileType::BeamEmitterRedWest },
};
// The same six colors shining straight up.
inline constexpr TileRun beamEmitterUpTiles { TileType::BeamEmitterGreenUp, TileType::BeamEmitterRedUp };
// And straight down.
inline constexpr TileRun beamEmitterDownTiles { TileType::BeamEmitterGreenDown, TileType::BeamEmitterRedDown };
// All of these again, in a frame of crystal.
inline constexpr std::array crystalBeamEmitterTiles {
    TileRun { TileType::CrystalBeamEmitterGreenNorth, TileType::CrystalBeamEmitterGreenWest },
    TileRun { TileType::CrystalBeamEmitterOrangeNorth, TileType::CrystalBeamEmitterOrangeWest },
    TileRun { TileType::CrystalBeamEmitterPinkNorth, TileType::CrystalBeamEmitterPinkWest },
    TileRun { TileType::CrystalBeamEmitterBlueNorth, TileType::CrystalBeamEmitterBlueWest },
    TileRun { TileType::CrystalBeamEmitterYellowNorth, TileType::CrystalBeamEmitterYellowWest },
    TileRun { TileType::CrystalBeamEmitterRedNorth, TileType::CrystalBeamEmitterRedWest },
};
inline constexpr TileRun crystalBeamEmitterUpTiles {
    TileType::CrystalBeamEmitterGreenUp, TileType::CrystalBeamEmitterRedUp };
inline constexpr std::array<std::string_view, beamEmitterTiles.size()> beamColorNames {
    "green", "orange", "pink", "blue", "yellow", "red",
};

[[nodiscard]] constexpr std::optional<BeamColor> beamColorForTile(TileType tile)
{
    for (std::size_t color = 0; color < beamEmitterTiles.size(); ++color) {
        if (beamEmitterTiles[color].contains(tile) || crystalBeamEmitterTiles[color].contains(tile))
            return static_cast<BeamColor>(color);
    }
    for (const TileRun run : { beamEmitterUpTiles, crystalBeamEmitterUpTiles, beamEmitterDownTiles }) {
        if (run.contains(tile)) return static_cast<BeamColor>(run.indexOf(tile));
    }
    return std::nullopt;
}

[[nodiscard]] constexpr bool tileTypeIsBeamEmitter(TileType tile)
{
    return beamColorForTile(tile).has_value();
}

// A lamp in a frame of crystal. It is a crystal in everything, and shines.
[[nodiscard]] constexpr bool tileTypeIsCrystalBeamEmitter(TileType tile)
{
    return TileRun { TileType::CrystalBeamEmitterGreenNorth, TileType::CrystalBeamEmitterRedUp }.contains(tile);
}

// +1 for a lamp that shines straight up, -1 for one that shines straight down,
// 0 for all else.
[[nodiscard]] constexpr int beamEmitterVertical(TileType tile)
{
    if (beamEmitterUpTiles.contains(tile) || crystalBeamEmitterUpTiles.contains(tile)) return 1;
    return beamEmitterDownTiles.contains(tile) ? -1 : 0;
}

// The emitter of `color` casting `quarterTurns` clockwise turns from north.
[[nodiscard]] constexpr TileType beamEmitterTile(BeamColor color, uint32_t quarterTurns, bool crystal = false)
{
    const auto& tiles = crystal ? crystalBeamEmitterTiles : beamEmitterTiles;
    return tiles[static_cast<std::size_t>(color)][quarterTurns % 4];
}

// The lamp of `color` that shines up, or down. There is none in crystal that
// shines down.
[[nodiscard]] constexpr TileType beamEmitterVerticalTile(BeamColor color, int vertical, bool crystal = false)
{
    const TileRun& run = vertical > 0 ? (crystal ? crystalBeamEmitterUpTiles : beamEmitterUpTiles)
                                      : beamEmitterDownTiles;
    return run[static_cast<std::size_t>(color)];
}

// The same lamp in another color.
[[nodiscard]] constexpr TileType beamEmitterInColor(TileType lamp, BeamColor color)
{
    const bool crystal = tileTypeIsCrystalBeamEmitter(lamp);
    if (const int vertical = beamEmitterVertical(lamp)) return beamEmitterVerticalTile(color, vertical, crystal);
    for (const auto* colors : { &beamEmitterTiles, &crystalBeamEmitterTiles }) {
        for (const TileRun& run : *colors) {
            if (run.contains(lamp))
                return beamEmitterTile(color, static_cast<uint32_t>(run.indexOf(lamp)), crystal);
        }
    }
    return lamp;
}

// The colors that a Prism takes a lamp through, round and round. Blue and pink
// are not among them.
inline constexpr std::array prismColors { BeamColor::Red, BeamColor::Green, BeamColor::Yellow, BeamColor::Orange };

// What a Prism makes of `lamp`: the lamp itself when its color is not in the round.
[[nodiscard]] constexpr TileType prismaticLamp(TileType lamp)
{
    const auto color = beamColorForTile(lamp);
    for (std::size_t i = 0; color && i < prismColors.size(); ++i) {
        if (prismColors[i] == *color) return beamEmitterInColor(lamp, prismColors[(i + 1) % prismColors.size()]);
    }
    return lamp;
}

[[nodiscard]] constexpr std::string_view beamColorName(BeamColor color)
{
    return beamColorNames[static_cast<std::size_t>(color)];
}

[[nodiscard]] constexpr std::optional<BeamColor> beamColorFromName(std::string_view name)
{
    for (std::size_t color = 0; color < beamColorNames.size(); ++color) {
        if (beamColorNames[color] == name) return static_cast<BeamColor>(color);
    }
    return std::nullopt;
}

// The two kinds of mirror share everything but what Activate does: only a
// magic mirror reflects organic units. tileTypeIsMirror is true of both.
inline constexpr TileRun magicMirrorTiles { TileType::MagicMirrorNorthWest, TileType::MagicMirrorSouthEast };
// A magic mirror in crystal is organic: another one reflects it.
inline constexpr TileRun crystalMagicMirrorTiles {
    TileType::CrystalMagicMirrorNorthWest, TileType::CrystalMagicMirrorSouthEast };
inline constexpr TileRun plainMirrorTiles { TileType::PlainMirrorNorthWest, TileType::PlainMirrorSouthEast };

// Vertical mirrors, by what their second face looks at: up, then down.
inline constexpr TileRun magicMirrorUpTiles { TileType::MagicMirrorUpNorth, TileType::MagicMirrorUpWest };
inline constexpr TileRun magicMirrorDownTiles { TileType::MagicMirrorDownNorth, TileType::MagicMirrorDownWest };
inline constexpr TileRun plainMirrorUpTiles { TileType::PlainMirrorUpNorth, TileType::PlainMirrorUpWest };
inline constexpr TileRun plainMirrorDownTiles { TileType::PlainMirrorDownNorth, TileType::PlainMirrorDownWest };
inline constexpr TileRun magicVerticalMirrorTiles { magicMirrorUpTiles.first, magicMirrorDownTiles.last };
inline constexpr TileRun plainVerticalMirrorTiles { plainMirrorUpTiles.first, plainMirrorDownTiles.last };

[[nodiscard]] constexpr bool tileTypeIsMagicMirror(TileType tile)
{
    return magicMirrorTiles.contains(tile) || crystalMagicMirrorTiles.contains(tile) ||
        magicVerticalMirrorTiles.contains(tile);
}
[[nodiscard]] constexpr bool tileTypeIsPlainMirror(TileType tile)
{
    return plainMirrorTiles.contains(tile) || plainVerticalMirrorTiles.contains(tile);
}
[[nodiscard]] constexpr bool tileTypeIsVerticalMirror(TileType tile)
{
    return magicVerticalMirrorTiles.contains(tile) || plainVerticalMirrorTiles.contains(tile);
}
// +1 for a mirror that looks up, -1 for one that looks down, 0 for all else.
[[nodiscard]] constexpr int mirrorVerticalFace(TileType tile)
{
    if (magicMirrorUpTiles.contains(tile) || plainMirrorUpTiles.contains(tile)) return 1;
    return tileTypeIsVerticalMirror(tile) ? -1 : 0;
}
[[nodiscard]] constexpr bool tileTypeIsMirror(TileType tile)
{
    return tileTypeIsMagicMirror(tile) || tileTypeIsPlainMirror(tile);
}

// The mirror of the other kind with the same faces. Any other tile is
// returned as it is, as is a mirror already of the kind asked for. One in
// crystal has no other frame here: it becomes the ordinary magic mirror.
[[nodiscard]] constexpr TileType magicMirrorTileFor(TileType tile)
{
    if (plainVerticalMirrorTiles.contains(tile)) return magicVerticalMirrorTiles[plainVerticalMirrorTiles.indexOf(tile)];
    if (crystalMagicMirrorTiles.contains(tile)) return magicMirrorTiles[crystalMagicMirrorTiles.indexOf(tile)];
    return plainMirrorTiles.contains(tile) ? magicMirrorTiles[plainMirrorTiles.indexOf(tile)] : tile;
}

[[nodiscard]] constexpr TileType plainMirrorTileFor(TileType tile)
{
    if (magicVerticalMirrorTiles.contains(tile)) return plainVerticalMirrorTiles[magicVerticalMirrorTiles.indexOf(tile)];
    return magicMirrorTiles.contains(tile) ? plainMirrorTiles[magicMirrorTiles.indexOf(tile)] : tile;
}

[[nodiscard]] constexpr bool tileTypeIsGate(TileType tile)
{
    return tile == TileType::Gate || tile == TileType::EnemyGate;
}

inline constexpr Vec3 enemyGateColor { 1.0f, 0.025f, 0.68f };

[[nodiscard]] constexpr bool tileTypeIsCrystal(TileType t) { return t == TileType::Crystal || t == TileType::SkippingCrystal || tileTypeIsCrystalBeamEmitter(t); }
[[nodiscard]] constexpr bool tileTypeIsSkippingStone(TileType t) { return t == TileType::RoundRock || t == TileType::SkippingCrystal; }
[[nodiscard]] constexpr bool tileTypeIsStone(TileType t) { return t == TileType::Rock || tileTypeIsSkippingStone(t) || tileTypeIsCrystal(t); }

[[nodiscard]] constexpr bool tileTypeIsWaterStream(TileType tile)
{
    return TileRun { TileType::StreamUp, TileType::StreamLeft }.contains(tile);
}

[[nodiscard]] constexpr bool tileTypeIsWater(TileType tile)
{
    return tile == TileType::Water || tileTypeIsWaterStream(tile);
}

// Ground and walls come in variants that differ only in their rock. The first
// ground and the first stone wall are older than the others, and so not next
// to them.
inline constexpr TileRun groundRockTiles { TileType::GroundRock02, TileType::GroundRock10 };
inline constexpr TileRun wallStoneTiles { TileType::WallStone02, TileType::WallStone08 };
inline constexpr TileRun cliffWallTiles { TileType::CliffWall, TileType::CliffWall02 };
inline constexpr std::size_t groundRockVariantCount = 10;
inline constexpr std::size_t wallStoneVariantCount = 8;
inline constexpr std::size_t cliffWallVariantCount = 2;

[[nodiscard]] constexpr bool tileTypeIsGround(TileType tile)
{
    return tile == TileType::Ground || groundRockTiles.contains(tile);
}

[[nodiscard]] constexpr uint32_t groundRockVariantFor(TileType tile)
{
    return groundRockTiles.contains(tile) ? groundRockTiles.indexOf(tile) + 1 : 0;
}

[[nodiscard]] constexpr uint32_t wallStoneVariantFor(TileType tile)
{
    return wallStoneTiles.contains(tile) ? wallStoneTiles.indexOf(tile) + 1 : 0;
}

[[nodiscard]] constexpr bool tileTypeIsCliffWall(TileType tile) { return cliffWallTiles.contains(tile); }

[[nodiscard]] constexpr uint32_t cliffWallVariantFor(TileType tile)
{
    return tileTypeIsCliffWall(tile) ? cliffWallTiles.indexOf(tile) : 0;
}

// The families of joined walls follow one another in the order of JoinedWall,
// with the same number of variants each.
inline constexpr std::size_t joinedWallVariantCount = 4;
inline constexpr TileRun joinedWallTiles { TileType::HedgeWall, TileType::PackedSnowWall04 };
static_assert(joinedWallTiles.indexOf(joinedWallTiles.last) + 1 == joinedWallFamilyCount * joinedWallVariantCount);

[[nodiscard]] constexpr JoinedWall joinedWallFor(TileType tile)
{
    return joinedWallTiles.contains(tile)
        ? static_cast<JoinedWall>(joinedWallTiles.indexOf(tile) / joinedWallVariantCount + 1)
        : JoinedWall::None;
}

[[nodiscard]] constexpr uint32_t joinedWallVariantFor(TileType tile)
{
    return joinedWallTiles.contains(tile)
        ? static_cast<uint32_t>(joinedWallTiles.indexOf(tile) % joinedWallVariantCount) : 0;
}

// The first variant of a family.
[[nodiscard]] constexpr TileType joinedWallTile(JoinedWall family)
{
    return joinedWallTiles[(static_cast<std::size_t>(family) - 1) * joinedWallVariantCount];
}

[[nodiscard]] constexpr bool tileTypeIsWall(TileType tile)
{
    return tile == TileType::Wall || wallStoneTiles.contains(tile) || tileTypeIsCliffWall(tile) ||
        joinedWallTiles.contains(tile);
}

[[nodiscard]] constexpr bool tileTypeHasSplatTop(TileType tile)
{
    return tileTypeIsGround(tile) || tileTypeIsCliffWall(tile);
}

// Behavioural traits shared by families of tiles. Combine with `|`.
enum class TileProperty : uint8_t {
    None = 0,
    // A floor plate: a thin tile that units, and mirrors, may occupy. Plates
    // may be authored with something already standing on them (see the
    // `@plate` screen directive), and each kind reacts to its occupant: a
    // pressure plate drives gates and rotators, a rotator turns what stands
    // on it, and an End is where heroes finish.
    Plate = 1U << 0U,
    // Thin traversable floor geometry. Plates imply this visually; rails use
    // it without gaining plate stacking/activation semantics.
    Surface = 1U << 1U,
    // Characters, crystal items (the lamps in crystal too) and turrets share eligibility for organic-only
    // effects, including turret targeting and magic mirror reflection.
    Organic = 1U << 2U,
};

[[nodiscard]] constexpr TileProperty operator|(TileProperty left, TileProperty right)
{
    return static_cast<TileProperty>(
        static_cast<uint32_t>(left) | static_cast<uint32_t>(right));
}

[[nodiscard]] constexpr bool hasProperty(TileProperty set, TileProperty property)
{
    return (static_cast<uint32_t>(set) & static_cast<uint32_t>(property)) ==
        static_cast<uint32_t>(property) &&
        property != TileProperty::None;
}

struct TileTypeDefinition {
    TileType type = TileType::Ground;
    char character = ' ';
    std::string_view name;
    Vec4 activeColor {};
    Vec4 inactiveColor {};
    TileProperty properties = TileProperty::None;
};

[[nodiscard]] constexpr TileTypeDefinition heroStartDefinition(
    CharacterType type, char symbol, Vec4 color)
{
    const auto& hero = characterDefinition(type);
    const auto name = hero.startTile == TileType::Player ? "Player" : hero.displayName;
    return { hero.startTile, symbol, name, color, {}, TileProperty::Organic };
}

[[nodiscard]] constexpr TileTypeDefinition wardrobeDefinition(CharacterType type, char symbol)
{
    const auto& hero = characterDefinition(type);
    return { hero.wardrobeTile, symbol, hero.wardrobeName, { 1.0f, 1.0f, 1.0f, 1.0f } };
}

// In the order of TileType.
inline constexpr std::array<TileTypeDefinition, tileTypeCount> tileTypeDefinitionTable {
    TileTypeDefinition { TileType::Air, ' ', "Air", { 0.0f, 0.0f, 0.0f, 0.0f } },
    TileTypeDefinition { TileType::Ground, '.', "Ground", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::Wall, '#', "Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::End, 'E', "End", { 1.0f, 0.46f, 0.045f, 1.0f }, { 0.22f, 0.065f, 0.012f, 1.0f }, TileProperty::Plate },
    TileTypeDefinition { TileType::PressurePlate, 'P', "Pressure", { 0.92f, 0.12f, 0.10f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::Gate, 'G', "Gate", { 1.0f, 0.72f, 0.12f, 0.82f }, { 1.0f, 0.72f, 0.12f, 0.0f } },
    TileTypeDefinition { TileType::RotatorClockwise, ')', "Rotator Clockwise", { 0.24f, 0.62f, 0.92f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::RotatorCounterClockwise, '(', "Rotator Counter-Clockwise", { 0.24f, 0.62f, 0.92f, 1.0f }, {}, TileProperty::Plate },
    heroStartDefinition(CharacterType::Lorekeeper, 'C', { 0.0f, 1.0f, 0.15f, 1.0f }),
    heroStartDefinition(CharacterType::Rogue, 'Q', { 0.0f, 1.0f, 0.15f, 1.0f }),
    heroStartDefinition(CharacterType::Knight, 'K', { 0.25f, 0.55f, 1.0f, 1.0f }),
    heroStartDefinition(CharacterType::Thief, 'U', { 0.35f, 0.72f, 0.28f, 1.0f }),
    heroStartDefinition(CharacterType::Witch, 'H', { 0.62f, 0.25f, 0.82f, 1.0f }),
    heroStartDefinition(CharacterType::Bard, 'B', { 0.94f, 0.44f, 0.82f, 1.0f }),
    TileTypeDefinition { TileType::Rock, 'R', "Rock", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::Ice, 'I', "Ice", { 0.18f, 0.80f, 0.76f, 1.0f } },
    TileTypeDefinition { TileType::Water, 'W', "Water", { 0.08f, 0.34f, 0.78f, 1.0f } },
    TileTypeDefinition { TileType::Ladder, 'L', "Ladder", { 0.43f, 0.22f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::ConveyorUp, '^', "Conveyor Up", { 0.22f, 0.56f, 0.95f, 1.0f } },
    TileTypeDefinition { TileType::ConveyorDown, 'v', "Conveyor Down", { 0.22f, 0.56f, 0.95f, 1.0f } },
    TileTypeDefinition { TileType::ConveyorRight, '>', "Conveyor Right", { 0.22f, 0.56f, 0.95f, 1.0f } },
    TileTypeDefinition { TileType::ConveyorLeft, '<', "Conveyor Left", { 0.22f, 0.56f, 0.95f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorNorthWest, '1', "Mirror North-West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorNorthEast, '2', "Mirror North-East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorSouthWest, '3', "Mirror South-West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorSouthEast, '4', "Mirror South-East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::Enemy, 'N', "Enemy", { 0.75f, 0.18f, 0.12f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::TurretNorth, 'n', "Turret North", { 0.72f, 0.48f, 0.16f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::TurretEast, 'e', "Turret East", { 0.72f, 0.48f, 0.16f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::TurretSouth, 's', "Turret South", { 0.72f, 0.48f, 0.16f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::TurretWest, 'w', "Turret West", { 0.72f, 0.48f, 0.16f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::Elevator, '=', "Elevator", { 0.86f, 0.88f, 0.92f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::RailStraightNorthSouth, '|', "Rail Straight North-South", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Surface },
    TileTypeDefinition { TileType::RailStraightEastWest, '-', "Rail Straight East-West", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Surface },
    TileTypeDefinition { TileType::RailCornerNorthEast, '5', "Rail Corner North-East", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Surface },
    TileTypeDefinition { TileType::RailCornerSouthEast, '6', "Rail Corner South-East", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Surface },
    TileTypeDefinition { TileType::RailCornerSouthWest, '7', "Rail Corner South-West", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Surface },
    TileTypeDefinition { TileType::RailCornerNorthWest, '8', "Rail Corner North-West", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Surface },
    TileTypeDefinition { TileType::RailStopNorthSouth, '!', "Rail Stop North-South", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Plate | TileProperty::Surface },
    TileTypeDefinition { TileType::RailStopEastWest, '_', "Rail Stop East-West", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Plate | TileProperty::Surface },
    TileTypeDefinition { TileType::Minecart, 'M', "Minecart", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PortalNorth, 'O', "Portal North", { 0.64f, 0.30f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::PortalEast, 'o', "Portal East", { 0.64f, 0.30f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::PortalSouth, 'p', "Portal South", { 0.64f, 0.30f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::PortalWest, 'q', "Portal West", { 0.64f, 0.30f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::LockPlate, 'J', "Lock Plate", { 0.70f, 0.48f, 0.90f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::ButtonNorth, 'b', "Button North", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::MinecartGate, 'g', "Minecart Gate", { 0.92f, 0.66f, 0.22f, 1.0f } },
    TileTypeDefinition { TileType::LecternSouth, 'T', "Lectern South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock02, 'A', "Ground Rock 02", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock03, 'F', "Ground Rock 03", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock04, 'S', "Ground Rock 04", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock05, 'V', "Ground Rock 05", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock06, 'X', "Ground Rock 06", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock07, 'Y', "Ground Rock 07", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock08, 'Z', "Ground Rock 08", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock09, 'a', "Ground Rock 09", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::GroundRock10, 'c', "Ground Rock 10", { 0.82f, 0.82f, 0.84f, 1.0f } },
    TileTypeDefinition { TileType::LecternNorth, 't', "Lectern North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LecternEast, 'j', "Lectern East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LecternWest, 'l', "Lectern West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    wardrobeDefinition(CharacterType::Lorekeeper, '0'),
    wardrobeDefinition(CharacterType::Rogue, '9'),
    wardrobeDefinition(CharacterType::Knight, '+'),
    wardrobeDefinition(CharacterType::Thief, '*'),
    wardrobeDefinition(CharacterType::Witch, '/'),
    wardrobeDefinition(CharacterType::Bard, '?'),
    TileTypeDefinition { TileType::WallStone02, 'd', "Wall Stone 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::WallStone03, 'f', "Wall Stone 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::WallStone04, 'h', "Wall Stone 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::WallStone05, 'i', "Wall Stone 05", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::WallStone06, 'k', "Wall Stone 06", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::WallStone07, 'm', "Wall Stone 07", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::WallStone08, 'r', "Wall Stone 08", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::CliffWall, 'u', "Cliff Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::CliffWall02, 'x', "Cliff Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::ButtonEast, 'y', "Button East", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::ButtonSouth, 'z', "Button South", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::ButtonWest, '~', "Button West", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::LeverNorth, '%', "Lever North", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::LeverEast, '&', "Lever East", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::LeverSouth, '[', "Lever South", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::LeverWest, ']', "Lever West", { 0.95f, 0.55f, 0.16f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::RobotNorth, '{', "Robot North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::RobotEast, '}', "Robot East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::RobotSouth, ':', "Robot South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::RobotWest, ';', "Robot West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LilyPad, '$', "Lily Pad", { 0.30f, 0.64f, 0.18f, 1.0f } },
    TileTypeDefinition { TileType::StreamUp, '\'', "Water Stream Up", { 0.08f, 0.34f, 0.78f, 1.0f } },
    TileTypeDefinition { TileType::StreamRight, '"', "Water Stream Right", { 0.08f, 0.34f, 0.78f, 1.0f } },
    TileTypeDefinition { TileType::StreamDown, ',', "Water Stream Down", { 0.08f, 0.34f, 0.78f, 1.0f } },
    TileTypeDefinition { TileType::StreamLeft, '`', "Water Stream Left", { 0.08f, 0.34f, 0.78f, 1.0f } },
    TileTypeDefinition { TileType::RoundRock, '\\', "Round Rock", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::Crystal, '\x01', "Crystal", { 1.0f, 1.0f, 1.0f, 0.84f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::SkippingCrystal, '\x02', "Skipping Crystal", { 1.0f, 1.0f, 1.0f, 0.84f }, {}, TileProperty::Organic },
    heroStartDefinition(CharacterType::Cleric, '\x03', { 1.0f, 0.82f, 0.24f, 1.0f }),
    wardrobeDefinition(CharacterType::Cleric, '\x04'),
    heroStartDefinition(CharacterType::Ranger, '\x05', { 0.32f, 0.60f, 0.28f, 1.0f }),
    wardrobeDefinition(CharacterType::Ranger, '\x06'),
    heroStartDefinition(CharacterType::Druid, '\x07', { 0.35f, 0.72f, 0.28f, 1.0f }),
    wardrobeDefinition(CharacterType::Druid, '\x08'),
    TileTypeDefinition { TileType::EnemyGate, '\x0e', "Enemy Gate", { 1.0f, 0.025f, 0.68f, 0.92f }, { 1.0f, 0.025f, 0.68f, 0.0f } },
    TileTypeDefinition { TileType::BeamEmitterGreenNorth, '\x0f', "Green Beam Emitter North", { 0.20f, 1.0f, 0.42f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterGreenEast, '\x10', "Green Beam Emitter East", { 0.20f, 1.0f, 0.42f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterGreenSouth, '\x11', "Green Beam Emitter South", { 0.20f, 1.0f, 0.42f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterGreenWest, '\x12', "Green Beam Emitter West", { 0.20f, 1.0f, 0.42f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorNorthWest, '\x13', "Plain Mirror North-West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorNorthEast, '\x14', "Plain Mirror North-East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorSouthWest, '\x15', "Plain Mirror South-West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorSouthEast, '\x16', "Plain Mirror South-East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterOrangeNorth, '\x17', "Orange Beam Emitter North", { 1.0f, 0.42f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterOrangeEast, '\x18', "Orange Beam Emitter East", { 1.0f, 0.42f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterOrangeSouth, '\x19', "Orange Beam Emitter South", { 1.0f, 0.42f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterOrangeWest, '\x1a', "Orange Beam Emitter West", { 1.0f, 0.42f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterPinkNorth, '\x1b', "Pink Beam Emitter North", { 1.0f, 0.12f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterPinkEast, '\x1c', "Pink Beam Emitter East", { 1.0f, 0.12f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterPinkSouth, '\x1d', "Pink Beam Emitter South", { 1.0f, 0.12f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterPinkWest, '\x1e', "Pink Beam Emitter West", { 1.0f, 0.12f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterBlueNorth, '\x1f', "Blue Beam Emitter North", { 0.08f, 0.95f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterBlueEast, '\x7f', "Blue Beam Emitter East", { 0.08f, 0.95f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterBlueSouth, '\x80', "Blue Beam Emitter South", { 0.08f, 0.95f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterBlueWest, '\x81', "Blue Beam Emitter West", { 0.08f, 0.95f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterYellowNorth, '\x82', "Yellow Beam Emitter North", { 1.0f, 0.92f, 0.06f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterYellowEast, '\x83', "Yellow Beam Emitter East", { 1.0f, 0.92f, 0.06f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterYellowSouth, '\x84', "Yellow Beam Emitter South", { 1.0f, 0.92f, 0.06f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterYellowWest, '\x85', "Yellow Beam Emitter West", { 1.0f, 0.92f, 0.06f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterRedNorth, '\x86', "Red Beam Emitter North", { 1.0f, 0.06f, 0.04f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterRedEast, '\x87', "Red Beam Emitter East", { 1.0f, 0.06f, 0.04f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterRedSouth, '\x88', "Red Beam Emitter South", { 1.0f, 0.06f, 0.04f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterRedWest, '\x89', "Red Beam Emitter West", { 1.0f, 0.06f, 0.04f, 1.0f } },
    TileTypeDefinition { TileType::Gem, '\x8a', "Gem", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::GemReceiver, '\x8b', "Gem Receiver", { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, TileProperty::Plate },
    heroStartDefinition(CharacterType::Engineer, '\x8c', { 0.94f, 0.64f, 0.22f, 1.0f }),
    wardrobeDefinition(CharacterType::Engineer, '\x8d'),
    TileTypeDefinition { TileType::PowerupForcePush, '\x8e', "Force Push", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::PowerupRotator, '\x8f', "Rotator", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::FenceNorth, '\x90', "Fence North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::FenceEast, '\x91', "Fence East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::FenceSouth, '\x92', "Fence South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::FenceWest, '\x93', "Fence West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::CrumblingFloor, '\x94', "Crumbling Floor", { 0.88f, 0.52f, 0.32f, 1.0f } },
    TileTypeDefinition { TileType::PistonNorth, '\x95', "Piston North", { 0.95f, 0.55f, 0.16f, 1.0f } },
    TileTypeDefinition { TileType::PistonEast, '\x96', "Piston East", { 0.95f, 0.55f, 0.16f, 1.0f } },
    TileTypeDefinition { TileType::PistonSouth, '\x97', "Piston South", { 0.95f, 0.55f, 0.16f, 1.0f } },
    TileTypeDefinition { TileType::PistonWest, '\x98', "Piston West", { 0.95f, 0.55f, 0.16f, 1.0f } },
    TileTypeDefinition { TileType::HedgeWall, '\x99', "Hedge Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::HedgeWall02, '\x9a', "Hedge Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::HedgeWall03, '\x9b', "Hedge Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::HedgeWall04, '\x9c', "Hedge Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::SandstoneWall, '\x9d', "Sandstone Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::SandstoneWall02, '\x9e', "Sandstone Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::SandstoneWall03, '\x9f', "Sandstone Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::SandstoneWall04, '\xa0', "Sandstone Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BasaltWall, '\xa1', "Basalt Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BasaltWall02, '\xa2', "Basalt Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BasaltWall03, '\xa3', "Basalt Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BasaltWall04, '\xa4', "Basalt Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MossyRuinWall, '\xa5', "Mossy Ruin Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MossyRuinWall02, '\xa6', "Mossy Ruin Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MossyRuinWall03, '\xa7', "Mossy Ruin Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MossyRuinWall04, '\xa8', "Mossy Ruin Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LogPalisadeWall, '\xa9', "Log Palisade Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LogPalisadeWall02, '\xaa', "Log Palisade Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LogPalisadeWall03, '\xab', "Log Palisade Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::LogPalisadeWall04, '\xac', "Log Palisade Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::AdobeWall, '\xad', "Adobe Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::AdobeWall02, '\xae', "Adobe Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::AdobeWall03, '\xaf', "Adobe Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::AdobeWall04, '\xb0', "Adobe Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::StackedSlateWall, '\xb1', "Stacked Slate Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::StackedSlateWall02, '\xb2', "Stacked Slate Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::StackedSlateWall03, '\xb3', "Stacked Slate Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::StackedSlateWall04, '\xb4', "Stacked Slate Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::IceBlockWall, '\xb5', "Ice Block Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::IceBlockWall02, '\xb6', "Ice Block Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::IceBlockWall03, '\xb7', "Ice Block Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::IceBlockWall04, '\xb8', "Ice Block Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PackedSnowWall, '\xb9', "Packed Snow Wall", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PackedSnowWall02, '\xba', "Packed Snow Wall 02", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PackedSnowWall03, '\xbb', "Packed Snow Wall 03", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PackedSnowWall04, '\xbc', "Packed Snow Wall 04", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorUpNorth, '\xbd', "Magic Mirror Up North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorUpEast, '\xbe', "Magic Mirror Up East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorUpSouth, '\xbf', "Magic Mirror Up South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorUpWest, '\xc0', "Magic Mirror Up West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorDownNorth, '\xc1', "Magic Mirror Down North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorDownEast, '\xc2', "Magic Mirror Down East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorDownSouth, '\xc3', "Magic Mirror Down South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::MagicMirrorDownWest, '\xc4', "Magic Mirror Down West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorUpNorth, '\xc5', "Plain Mirror Up North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorUpEast, '\xc6', "Plain Mirror Up East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorUpSouth, '\xc7', "Plain Mirror Up South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorUpWest, '\xc8', "Plain Mirror Up West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorDownNorth, '\xc9', "Plain Mirror Down North", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorDownEast, '\xca', "Plain Mirror Down East", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorDownSouth, '\xcb', "Plain Mirror Down South", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PlainMirrorDownWest, '\xcc', "Plain Mirror Down West", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::GrateFloor, '\xcd', "Grate Floor", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::PistonUp, '\xce', "Piston Up", { 0.95f, 0.55f, 0.16f, 1.0f } },
    TileTypeDefinition { TileType::Tree, '\xcf', "Tree", { 1.0f, 1.0f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterGreenUp, '\xd0', "Green Beam Emitter Up", { 0.20f, 1.0f, 0.42f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterOrangeUp, '\xd1', "Orange Beam Emitter Up", { 1.0f, 0.42f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterPinkUp, '\xd2', "Pink Beam Emitter Up", { 1.0f, 0.12f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterBlueUp, '\xd3', "Blue Beam Emitter Up", { 0.08f, 0.95f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterYellowUp, '\xd4', "Yellow Beam Emitter Up", { 1.0f, 0.92f, 0.06f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterRedUp, '\xd5', "Red Beam Emitter Up", { 1.0f, 0.06f, 0.04f, 1.0f } },
    TileTypeDefinition { TileType::CrystalBeamEmitterGreenNorth, '\xd6', "Green Crystal Beam Emitter North", { 0.20f, 1.0f, 0.42f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterGreenEast, '\xd7', "Green Crystal Beam Emitter East", { 0.20f, 1.0f, 0.42f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterGreenSouth, '\xd8', "Green Crystal Beam Emitter South", { 0.20f, 1.0f, 0.42f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterGreenWest, '\xd9', "Green Crystal Beam Emitter West", { 0.20f, 1.0f, 0.42f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterOrangeNorth, '\xda', "Orange Crystal Beam Emitter North", { 1.0f, 0.42f, 0.08f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterOrangeEast, '\xdb', "Orange Crystal Beam Emitter East", { 1.0f, 0.42f, 0.08f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterOrangeSouth, '\xdc', "Orange Crystal Beam Emitter South", { 1.0f, 0.42f, 0.08f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterOrangeWest, '\xdd', "Orange Crystal Beam Emitter West", { 1.0f, 0.42f, 0.08f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterPinkNorth, '\xde', "Pink Crystal Beam Emitter North", { 1.0f, 0.12f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterPinkEast, '\xdf', "Pink Crystal Beam Emitter East", { 1.0f, 0.12f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterPinkSouth, '\xe0', "Pink Crystal Beam Emitter South", { 1.0f, 0.12f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterPinkWest, '\xe1', "Pink Crystal Beam Emitter West", { 1.0f, 0.12f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterBlueNorth, '\xe2', "Blue Crystal Beam Emitter North", { 0.08f, 0.95f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterBlueEast, '\xe3', "Blue Crystal Beam Emitter East", { 0.08f, 0.95f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterBlueSouth, '\xe4', "Blue Crystal Beam Emitter South", { 0.08f, 0.95f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterBlueWest, '\xe5', "Blue Crystal Beam Emitter West", { 0.08f, 0.95f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterYellowNorth, '\xe6', "Yellow Crystal Beam Emitter North", { 1.0f, 0.92f, 0.06f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterYellowEast, '\xe7', "Yellow Crystal Beam Emitter East", { 1.0f, 0.92f, 0.06f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterYellowSouth, '\xe8', "Yellow Crystal Beam Emitter South", { 1.0f, 0.92f, 0.06f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterYellowWest, '\xe9', "Yellow Crystal Beam Emitter West", { 1.0f, 0.92f, 0.06f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterRedNorth, '\xea', "Red Crystal Beam Emitter North", { 1.0f, 0.06f, 0.04f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterRedEast, '\xeb', "Red Crystal Beam Emitter East", { 1.0f, 0.06f, 0.04f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterRedSouth, '\xec', "Red Crystal Beam Emitter South", { 1.0f, 0.06f, 0.04f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterRedWest, '\xed', "Red Crystal Beam Emitter West", { 1.0f, 0.06f, 0.04f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterGreenUp, '\xee', "Green Crystal Beam Emitter Up", { 0.20f, 1.0f, 0.42f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterOrangeUp, '\xef', "Orange Crystal Beam Emitter Up", { 1.0f, 0.42f, 0.08f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterPinkUp, '\xf0', "Pink Crystal Beam Emitter Up", { 1.0f, 0.12f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterBlueUp, '\xf1', "Blue Crystal Beam Emitter Up", { 0.08f, 0.95f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterYellowUp, '\xf2', "Yellow Crystal Beam Emitter Up", { 1.0f, 0.92f, 0.06f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalBeamEmitterRedUp, '\xf3', "Red Crystal Beam Emitter Up", { 1.0f, 0.06f, 0.04f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::BeamEmitterGreenDown, '\xf4', "Green Beam Emitter Down", { 0.20f, 1.0f, 0.42f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterOrangeDown, '\xf5', "Orange Beam Emitter Down", { 1.0f, 0.42f, 0.08f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterPinkDown, '\xf6', "Pink Beam Emitter Down", { 1.0f, 0.12f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterBlueDown, '\xf7', "Blue Beam Emitter Down", { 0.08f, 0.95f, 1.0f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterYellowDown, '\xf8', "Yellow Beam Emitter Down", { 1.0f, 0.92f, 0.06f, 1.0f } },
    TileTypeDefinition { TileType::BeamEmitterRedDown, '\xf9', "Red Beam Emitter Down", { 1.0f, 0.06f, 0.04f, 1.0f } },
    TileTypeDefinition { TileType::PowerupPrism, '\xfa', "Prism", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Plate },
    TileTypeDefinition { TileType::CrystalMagicMirrorNorthWest, '\xfb', "Crystal Magic Mirror North-West", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalMagicMirrorNorthEast, '\xfc', "Crystal Magic Mirror North-East", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalMagicMirrorSouthWest, '\xfd', "Crystal Magic Mirror South-West", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Organic },
    TileTypeDefinition { TileType::CrystalMagicMirrorSouthEast, '\xfe', "Crystal Magic Mirror South-East", { 1.0f, 1.0f, 1.0f, 1.0f }, {}, TileProperty::Organic },
};

[[nodiscard]] constexpr const auto& tileTypeDefinitions() { return tileTypeDefinitionTable; }
[[nodiscard]] char tileTypeToChar(TileType type);
[[nodiscard]] std::optional<TileType> charToTileType(char character);
[[nodiscard]] std::string_view tileTypeName(TileType type);
// UI labels may differ from the unique names used by assets and saved data.
// The mirrors are one such case: a magic mirror is stored as "Mirror ..."
// (the vertical ones as "Magic Mirror Up ...") and shown as "Magic Mirror ...",
// and a plain one is stored as
// "Plain Mirror ..." and shown as "Mirror ...".
[[nodiscard]] std::string_view tileTypeDisplayName(TileType type);
// tileTypeDisplayName() in the active language, for anything a player
// reads. The two above stay English: files, developer tools and tests name
// tiles by them. Defined in Localization.cpp, beside the registry it reads.
[[nodiscard]] std::string_view tileTypeLocalizedName(TileType type);
// Inverse of tileTypeName; empty for unknown names.
[[nodiscard]] std::optional<TileType> tileTypeFromName(std::string_view name);

inline constexpr auto tilePropertiesByType = [] {
    std::array<TileProperty, tileTypeCount> properties {};
    for (const auto& definition : tileTypeDefinitionTable)
        properties[static_cast<std::size_t>(definition.type)] = definition.properties;
    return properties;
}();

[[nodiscard]] constexpr bool tileTypeHasProperty(TileType type, TileProperty property)
{
    const auto index = static_cast<std::size_t>(type);
    return index < tileTypeCount && hasProperty(tilePropertiesByType[index], property);
}
[[nodiscard]] constexpr bool tileTypeIsOrganic(TileType type)
{
    return tileTypeHasProperty(type, TileProperty::Organic);
}

// Whether a bard's song moves an object: anything that can block the way, but not
// the mirrors, the lamps and the gems, unless in crystal.
[[nodiscard]] constexpr bool tileTypeFollowsSong(TileType type)
{
    return (!tileTypeIsMirror(type) || tileTypeIsOrganic(type)) && type != TileType::Gem &&
        (!tileTypeIsBeamEmitter(type) || tileTypeIsCrystalBeamEmitter(type));
}
// Pressure plates, rotators and Ends: see TileProperty::Plate.
[[nodiscard]] constexpr bool tileTypeIsPlate(TileType type)
{
    return tileTypeHasProperty(type, TileProperty::Plate);
}

// Tiles that differ only in their direction, clockwise from the one that
// their model is built in.
struct TileRing {
    std::array<TileType, 4> tiles {};
    std::size_t count = 4;
};

inline constexpr std::array tileRings {
    TileRing { { TileType::ConveyorUp, TileType::ConveyorRight, TileType::ConveyorDown, TileType::ConveyorLeft } },
    TileRing { { TileType::StreamUp, TileType::StreamRight, TileType::StreamDown, TileType::StreamLeft } },
    TileRing { { TileType::MagicMirrorNorthWest, TileType::MagicMirrorNorthEast,
        TileType::MagicMirrorSouthEast, TileType::MagicMirrorSouthWest } },
    TileRing { { TileType::CrystalMagicMirrorNorthWest, TileType::CrystalMagicMirrorNorthEast,
        TileType::CrystalMagicMirrorSouthEast, TileType::CrystalMagicMirrorSouthWest } },
    TileRing { { TileType::PlainMirrorNorthWest, TileType::PlainMirrorNorthEast,
        TileType::PlainMirrorSouthEast, TileType::PlainMirrorSouthWest } },
    TileRing { { TileType::MagicMirrorUpNorth, TileType::MagicMirrorUpEast,
        TileType::MagicMirrorUpSouth, TileType::MagicMirrorUpWest } },
    TileRing { { TileType::MagicMirrorDownNorth, TileType::MagicMirrorDownEast,
        TileType::MagicMirrorDownSouth, TileType::MagicMirrorDownWest } },
    TileRing { { TileType::PlainMirrorUpNorth, TileType::PlainMirrorUpEast,
        TileType::PlainMirrorUpSouth, TileType::PlainMirrorUpWest } },
    TileRing { { TileType::PlainMirrorDownNorth, TileType::PlainMirrorDownEast,
        TileType::PlainMirrorDownSouth, TileType::PlainMirrorDownWest } },
    TileRing { { TileType::TurretNorth, TileType::TurretEast, TileType::TurretSouth, TileType::TurretWest } },
    TileRing { { TileType::RobotNorth, TileType::RobotEast, TileType::RobotSouth, TileType::RobotWest } },
    TileRing { { TileType::BeamEmitterGreenNorth, TileType::BeamEmitterGreenEast,
        TileType::BeamEmitterGreenSouth, TileType::BeamEmitterGreenWest } },
    TileRing { { TileType::BeamEmitterOrangeNorth, TileType::BeamEmitterOrangeEast,
        TileType::BeamEmitterOrangeSouth, TileType::BeamEmitterOrangeWest } },
    TileRing { { TileType::BeamEmitterPinkNorth, TileType::BeamEmitterPinkEast,
        TileType::BeamEmitterPinkSouth, TileType::BeamEmitterPinkWest } },
    TileRing { { TileType::BeamEmitterBlueNorth, TileType::BeamEmitterBlueEast,
        TileType::BeamEmitterBlueSouth, TileType::BeamEmitterBlueWest } },
    TileRing { { TileType::BeamEmitterYellowNorth, TileType::BeamEmitterYellowEast,
        TileType::BeamEmitterYellowSouth, TileType::BeamEmitterYellowWest } },
    TileRing { { TileType::BeamEmitterRedNorth, TileType::BeamEmitterRedEast,
        TileType::BeamEmitterRedSouth, TileType::BeamEmitterRedWest } },
    TileRing { { TileType::CrystalBeamEmitterGreenNorth, TileType::CrystalBeamEmitterGreenEast,
        TileType::CrystalBeamEmitterGreenSouth, TileType::CrystalBeamEmitterGreenWest } },
    TileRing { { TileType::CrystalBeamEmitterOrangeNorth, TileType::CrystalBeamEmitterOrangeEast,
        TileType::CrystalBeamEmitterOrangeSouth, TileType::CrystalBeamEmitterOrangeWest } },
    TileRing { { TileType::CrystalBeamEmitterPinkNorth, TileType::CrystalBeamEmitterPinkEast,
        TileType::CrystalBeamEmitterPinkSouth, TileType::CrystalBeamEmitterPinkWest } },
    TileRing { { TileType::CrystalBeamEmitterBlueNorth, TileType::CrystalBeamEmitterBlueEast,
        TileType::CrystalBeamEmitterBlueSouth, TileType::CrystalBeamEmitterBlueWest } },
    TileRing { { TileType::CrystalBeamEmitterYellowNorth, TileType::CrystalBeamEmitterYellowEast,
        TileType::CrystalBeamEmitterYellowSouth, TileType::CrystalBeamEmitterYellowWest } },
    TileRing { { TileType::CrystalBeamEmitterRedNorth, TileType::CrystalBeamEmitterRedEast,
        TileType::CrystalBeamEmitterRedSouth, TileType::CrystalBeamEmitterRedWest } },
    TileRing { { TileType::ButtonNorth, TileType::ButtonEast, TileType::ButtonSouth, TileType::ButtonWest } },
    TileRing { { TileType::LeverNorth, TileType::LeverEast, TileType::LeverSouth, TileType::LeverWest } },
    TileRing { { TileType::LecternSouth, TileType::LecternWest, TileType::LecternNorth, TileType::LecternEast } },
    TileRing { { TileType::PortalNorth, TileType::PortalEast, TileType::PortalSouth, TileType::PortalWest } },
    TileRing { { TileType::FenceNorth, TileType::FenceEast, TileType::FenceSouth, TileType::FenceWest } },
    TileRing { { TileType::PistonNorth, TileType::PistonEast, TileType::PistonSouth, TileType::PistonWest } },
    TileRing { { TileType::RailCornerNorthWest, TileType::RailCornerNorthEast,
        TileType::RailCornerSouthEast, TileType::RailCornerSouthWest } },
    TileRing { { TileType::RailStraightNorthSouth, TileType::RailStraightEastWest }, 2 },
    TileRing { { TileType::RailStopNorthSouth, TileType::RailStopEastWest }, 2 },
};

// Which ring each tile is in, and its place there.
struct TileRingPlace {
    uint8_t ring = static_cast<uint8_t>(tileRings.size()); // None.
    uint8_t place = 0;
};

inline constexpr auto tileRingPlaces = [] {
    std::array<TileRingPlace, tileTypeCount> places {};
    for (std::size_t ring = 0; ring < tileRings.size(); ++ring) {
        for (std::size_t place = 0; place < tileRings[ring].count; ++place) {
            places[static_cast<std::size_t>(tileRings[ring].tiles[place])] = {
                static_cast<uint8_t>(ring), static_cast<uint8_t>(place) };
        }
    }
    return places;
}();

// Clockwise turns of a directional tile from the direction that its model is
// built in: from north for most, from the north-west corner for mirrors and
// rail corners, and from south for lecterns. Empty for any other tile.
[[nodiscard]] constexpr std::optional<uint32_t> tileTypeQuarterTurns(TileType type)
{
    const auto index = static_cast<std::size_t>(type);
    if (index >= tileTypeCount || tileRingPlaces[index].ring == tileRings.size()) return std::nullopt;
    return tileRingPlaces[index].place;
}

// Clockwise visual turns. Directional tiles encode their orientation in the
// tile type; other tiles retain their type and can use authored rotation data.
[[nodiscard]] constexpr TileType rotateTileType(TileType type, int quarterTurns)
{
    const auto place = tileTypeQuarterTurns(type);
    if (!place) return type;
    const TileRing& ring = tileRings[tileRingPlaces[static_cast<std::size_t>(type)].ring];
    return ring.tiles[(*place + static_cast<uint32_t>(quarterTurns % 4 + 4)) % ring.count];
}

// Collectible floor items share surface authoring with plates, without
// becoming signal sources or physical occupants.
struct PowerupDefinition {
    TileType tile;
    std::string_view name;
    CharacterAbility ability;
};

inline constexpr std::array powerupDefinitions {
    PowerupDefinition { TileType::PowerupForcePush, "force-push", CharacterAbility::ForcePush },
    PowerupDefinition { TileType::PowerupRotator, "rotator", CharacterAbility::Rotator },
    PowerupDefinition { TileType::PowerupPrism, "prism", CharacterAbility::Prism },
};

[[nodiscard]] constexpr const PowerupDefinition* powerupDefinition(TileType type)
{
    for (const auto& powerup : powerupDefinitions) {
        if (powerup.tile == type) return &powerup;
    }
    return nullptr;
}

[[nodiscard]] constexpr bool tileTypeIsPowerup(TileType type)
{
    return powerupDefinition(type) != nullptr;
}

[[nodiscard]] constexpr bool tileTypeIsButton(TileType type)
{
    return type == TileType::ButtonNorth || type == TileType::ButtonEast ||
        type == TileType::ButtonSouth || type == TileType::ButtonWest;
}
[[nodiscard]] constexpr bool tileTypeIsLever(TileType type)
{
    return TileRun { TileType::LeverNorth, TileType::LeverWest }.contains(type);
}
// Sources that drive linked devices: occupancy for pressure, Activate for
// button pulses and persistent lever toggles.
[[nodiscard]] constexpr bool tileTypeIsSignalSource(TileType type)
{
    return type == TileType::PressurePlate || tileTypeIsButton(type) || tileTypeIsLever(type);
}
inline constexpr auto startCharactersByTile = [] {
    std::array<std::optional<CharacterType>, tileTypeCount> characters {};
    for (const auto& hero : characterRoster) {
        characters[static_cast<std::size_t>(hero.startTile)] = hero.type;
    }
    return characters;
}();

inline constexpr auto wardrobeCharactersByTile = [] {
    std::array<std::optional<CharacterType>, tileTypeCount> characters {};
    for (const auto& hero : characterRoster) {
        characters[static_cast<std::size_t>(hero.wardrobeTile)] = hero.type;
    }
    return characters;
}();

[[nodiscard]] constexpr bool tileTypeIsPlayerStart(TileType tile)
{
    const auto index = static_cast<std::size_t>(tile);
    return index < tileTypeCount && startCharactersByTile[index].has_value();
}

// The generic player tile in old puzzles inherits the puzzle's character.
[[nodiscard]] constexpr CharacterType characterForStartTile(
    TileType tile, CharacterType legacyCharacter = CharacterType::Rogue)
{
    if (tile == TileType::Player || !tileTypeIsPlayerStart(tile)) return legacyCharacter;
    return *startCharactersByTile[static_cast<std::size_t>(tile)];
}

[[nodiscard]] constexpr TileType startTileForCharacter(CharacterType character)
{
    return characterDefinition(character).startTile;
}

[[nodiscard]] constexpr std::optional<CharacterType> wardrobeCharacterForTile(TileType tile)
{
    const auto index = static_cast<std::size_t>(tile);
    return index < tileTypeCount ? wardrobeCharactersByTile[index] : std::nullopt;
}

[[nodiscard]] constexpr bool tileTypeIsWardrobe(TileType tile)
{
    return wardrobeCharacterForTile(tile).has_value();
}

[[nodiscard]] constexpr TileType wardrobeTileForCharacter(CharacterType character)
{
    return characterDefinition(character).wardrobeTile;
}

[[nodiscard]] constexpr bool tileTypeIsLectern(TileType type)
{
    return type == TileType::LecternSouth || type == TileType::LecternNorth ||
        type == TileType::LecternEast || type == TileType::LecternWest;
}
[[nodiscard]] constexpr bool tileTypeIsRotator(TileType type)
{
    return type == TileType::RotatorClockwise || type == TileType::RotatorCounterClockwise;
}
[[nodiscard]] constexpr bool tileTypeIsLockPlate(TileType type) { return type == TileType::LockPlate; }
[[nodiscard]] constexpr bool tileTypeIsElevator(TileType type) { return type == TileType::Elevator; }
[[nodiscard]] constexpr bool tileTypeIsMinecart(TileType type) { return type == TileType::Minecart; }
[[nodiscard]] constexpr bool tileTypeIsRail(TileType type)
{
    return TileRun { TileType::RailStraightNorthSouth, TileType::RailStopEastWest }.contains(type);
}
[[nodiscard]] constexpr bool tileTypeIsRailStop(TileType type)
{
    return type == TileType::RailStopNorthSouth || type == TileType::RailStopEastWest;
}
[[nodiscard]] constexpr bool tileTypeIsConveyor(TileType type)
{
    return TileRun { TileType::ConveyorUp, TileType::ConveyorLeft }.contains(type);
}
[[nodiscard]] constexpr bool tileTypeIsTurret(TileType type)
{
    return TileRun { TileType::TurretNorth, TileType::TurretWest }.contains(type);
}
[[nodiscard]] constexpr bool tileTypeIsRobot(TileType type)
{
    return TileRun { TileType::RobotNorth, TileType::RobotWest }.contains(type);
}
// Movable non-character units represented by GameState::Movable.
[[nodiscard]] constexpr bool tileTypeIsMovableObject(TileType type)
{
    return tileTypeIsStone(type) || type == TileType::Gem || type == TileType::Ice || type == TileType::LilyPad ||
        type == TileType::Tree || tileTypeIsTurret(type) || tileTypeIsMirror(type) || tileTypeIsRobot(type) || tileTypeIsBeamEmitter(type);
}
// What an object link can join: movable objects with each other, and heroes that
// move as one.
[[nodiscard]] constexpr bool tileTypeCanSyncMoves(TileType type)
{
    return tileTypeIsMovableObject(type) || tileTypeIsPlayerStart(type);
}
[[nodiscard]] constexpr bool tileTypeOccupiesBoardCell(TileType type)
{
    return tileTypeIsPlayerStart(type) || type == TileType::Enemy || tileTypeIsMovableObject(type);
}
// What may stand on a plate, including when a board is authored that way:
// every unit that occupies a board cell (heroes, rocks, ice, turrets,
// enemies) and mirrors.
[[nodiscard]] constexpr bool tileTypeCanStandOnPlate(TileType type)
{
    return tileTypeOccupiesBoardCell(type) || tileTypeIsMinecart(type);
}
// Valid authored overlays, including a gate over any rail piece, and one over
// the end of a puzzle, which has to be open for a hero to get there.
[[nodiscard]] constexpr bool tileTypeCanCoverSurface(TileType occupant, TileType surface)
{
    if (occupant == TileType::MinecartGate) return tileTypeIsRail(surface);
    if (tileTypeIsMinecart(occupant)) return tileTypeIsRailStop(surface);
    if (tileTypeIsGate(occupant)) return surface == TileType::End;
    // A plate on the bed is pressed by what sinks onto it.
    if (tileTypeIsWater(occupant)) return surface == TileType::PressurePlate;
    return tileTypeOccupiesBoardCell(occupant) && tileTypeIsPlate(surface);
}
[[nodiscard]] constexpr bool tileTypeIsSolidBlock(TileType type)
{
    return tileTypeIsGround(type) || tileTypeIsWall(type) || type == TileType::CrumblingFloor ||
        type == TileType::GrateFloor || tileTypeIsMinecart(type) || tileTypeIsLectern(type) || tileTypeIsPiston(type);
}
// Whether water meets a bank at the side of it. Water runs on under a grate.
[[nodiscard]] constexpr bool tileTypeBanksWater(TileType type)
{
    return tileTypeIsSolidBlock(type) && type != TileType::GrateFloor;
}
[[nodiscard]] constexpr bool tileTypeSupportsEntity(TileType type)
{
    return tileTypeIsSolidBlock(type) || tileTypeIsWater(type);
}
[[nodiscard]] constexpr bool tileTypeAllowsEntity(TileType type)
{
    return type == TileType::Air || type == TileType::GrateFloor || type == TileType::Ladder || tileTypeIsWardrobe(type) ||
        tileTypeIsConveyor(type) || tileTypeIsPlate(type) || tileTypeIsRail(type);
}
// Thin floor-level tiles drawn as flat slabs.
[[nodiscard]] constexpr bool tileTypeIsSurfaceEntity(TileType type)
{
    return tileTypeIsPlate(type) || tileTypeHasProperty(type, TileProperty::Surface);
}
// Gameplay pieces that benefit from a readable silhouette. Terrain, water
// and passive rail pieces stay unoutlined.
[[nodiscard]] constexpr bool tileTypeHasInteractionOutline(TileType type)
{
    if (tileTypeIsRail(type)) {
        return false;
    }
    return tileTypeIsPlayerStart(type) || type == TileType::Enemy ||
        tileTypeIsMovableObject(type) || tileTypeIsPlate(type) ||
        tileTypeIsGate(type) || tileTypeIsPiston(type) || type == TileType::MinecartGate ||
        tileTypeIsElevator(type) || tileTypeIsMinecart(type) ||
        tileTypeIsLectern(type) || tileTypeIsWardrobe(type) ||
        type == TileType::Ladder || tileTypeIsConveyor(type);
}

// Fences and portals stand on the edge of a tile that they are named after:
// how to get from the tile to the cell across that edge. The front of a
// portal faces in.
inline constexpr TileRun fenceTiles { TileType::FenceNorth, TileType::FenceWest };
inline constexpr TileRun portalTiles { TileType::PortalNorth, TileType::PortalWest };

[[nodiscard]] constexpr bool tileTypeIsFence(TileType type) { return fenceTiles.contains(type); }

// What a grate can lie over, in the same cell (Puzzle::Fence). Over nothing at
// all, the grate is the tile of the cell.
[[nodiscard]] constexpr bool tileTypeFitsUnderGrate(TileType type)
{
    return tileTypeOccupiesBoardCell(type) || tileTypeIsPlate(type) || tileTypeIsConveyor(type);
}
[[nodiscard]] constexpr bool tileTypeIsPortal(TileType type) { return portalTiles.contains(type); }

[[nodiscard]] constexpr GridPosition fenceEdgeOffset(TileType type)
{
    return tileTypeIsFence(type) ? sideOffsets[fenceTiles.indexOf(type)] : GridPosition {};
}
[[nodiscard]] constexpr GridPosition portalEdgeOffset(TileType type)
{
    return tileTypeIsPortal(type) ? sideOffsets[portalTiles.indexOf(type)] : GridPosition {};
}

// N/E/S/W connector bits used to validate and traverse a rail system.
inline constexpr uint8_t railNorth = 1U << 0U;
inline constexpr uint8_t railEast = 1U << 1U;
inline constexpr uint8_t railSouth = 1U << 2U;
inline constexpr uint8_t railWest = 1U << 3U;
[[nodiscard]] uint8_t railConnectionMask(TileType type);
// The side a cart on `rail` leaves by when it faces `direction`: that one if
// the rail goes there, else the first side that it does go to.
[[nodiscard]] uint8_t railDirection(TileType rail, uint8_t direction = 0);
// Signed quarter turns one activation applies: +1 clockwise, -1
// counter-clockwise (seen from above). Empty for every other tile.
[[nodiscard]] constexpr std::optional<int> rotatorQuarterTurns(TileType type)
{
    if (!tileTypeIsRotator(type)) return std::nullopt;
    return type == TileType::RotatorClockwise ? 1 : -1;
}
[[nodiscard]] constexpr bool tileTypeAffectsCameraFit(TileType type)
{
    return type != TileType::Air && !tileTypeIsWater(type);
}
[[nodiscard]] Vec4 tileColor(TileType type, bool isActive = true);

[[nodiscard]] constexpr bool tileTypeDefinitionsContainCharacter(char character)
{
    for (const auto& definition : tileTypeDefinitionTable) {
        if (definition.character == character) return true;
    }
    return false;
}

static_assert([] {
    std::array<bool, 256> characters {};
    for (std::size_t i = 0; i < tileTypeCount; ++i) {
        const auto& definition = tileTypeDefinitionTable[i];
        bool& taken = characters[static_cast<unsigned char>(definition.character)];
        if (definition.type != static_cast<TileType>(i) || taken) return false;
        taken = true;
    }
    return true;
}(), "Tile definitions must be in the order of TileType, each with a character of its own.");

} // namespace sokoban
