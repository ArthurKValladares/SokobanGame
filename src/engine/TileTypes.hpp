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

[[nodiscard]] constexpr bool tileTypeIsPiston(TileType tile)
{
    return tile >= TileType::PistonNorth && tile <= TileType::PistonWest;
}

[[nodiscard]] constexpr std::optional<uint32_t> pistonOrientationQuarterTurns(TileType tile)
{
    return tileTypeIsPiston(tile)
        ? std::optional<uint32_t>(static_cast<uint32_t>(tile) -
              static_cast<uint32_t>(TileType::PistonNorth))
        : std::nullopt;
}

[[nodiscard]] constexpr bool tileTypeIsBeamEmitter(TileType tile)
{
    return (tile >= TileType::BeamEmitterGreenNorth &&
               tile <= TileType::BeamEmitterGreenWest) ||
        (tile >= TileType::BeamEmitterOrangeNorth &&
            tile <= TileType::BeamEmitterOrangeWest) ||
        (tile >= TileType::BeamEmitterPinkNorth &&
            tile <= TileType::BeamEmitterPinkWest) ||
        (tile >= TileType::BeamEmitterBlueNorth &&
            tile <= TileType::BeamEmitterBlueWest) ||
        (tile >= TileType::BeamEmitterYellowNorth &&
            tile <= TileType::BeamEmitterYellowWest) ||
        (tile >= TileType::BeamEmitterRedNorth &&
            tile <= TileType::BeamEmitterRedWest);
}

[[nodiscard]] constexpr std::optional<BeamColor> beamColorForTile(TileType tile)
{
    if (tile >= TileType::BeamEmitterGreenNorth && tile <= TileType::BeamEmitterGreenWest)
        return BeamColor::Green;
    if (tile >= TileType::BeamEmitterOrangeNorth && tile <= TileType::BeamEmitterOrangeWest)
        return BeamColor::Orange;
    if (tile >= TileType::BeamEmitterPinkNorth && tile <= TileType::BeamEmitterPinkWest)
        return BeamColor::Pink;
    if (tile >= TileType::BeamEmitterBlueNorth && tile <= TileType::BeamEmitterBlueWest)
        return BeamColor::Blue;
    if (tile >= TileType::BeamEmitterYellowNorth && tile <= TileType::BeamEmitterYellowWest)
        return BeamColor::Yellow;
    if (tile >= TileType::BeamEmitterRedNorth && tile <= TileType::BeamEmitterRedWest)
        return BeamColor::Red;
    return std::nullopt;
}

// Clockwise turns from north: the direction an authored emitter casts in.
[[nodiscard]] constexpr std::optional<uint32_t> beamEmitterOrientationQuarterTurns(
    TileType tile)
{
    const auto color = beamColorForTile(tile);
    if (!color) return std::nullopt;
    const TileType north = *color == BeamColor::Red ? TileType::BeamEmitterRedNorth
        : *color == BeamColor::Yellow ? TileType::BeamEmitterYellowNorth
        : *color == BeamColor::Blue ? TileType::BeamEmitterBlueNorth
        : *color == BeamColor::Pink ? TileType::BeamEmitterPinkNorth
        : *color == BeamColor::Orange ? TileType::BeamEmitterOrangeNorth
                                     : TileType::BeamEmitterGreenNorth;
    return static_cast<uint32_t>(tile) - static_cast<uint32_t>(north);
}

// The emitter of `color` casting `quarterTurns` clockwise turns from north.
[[nodiscard]] constexpr TileType beamEmitterTile(BeamColor color, uint32_t quarterTurns)
{
    const TileType north = color == BeamColor::Red ? TileType::BeamEmitterRedNorth
        : color == BeamColor::Yellow ? TileType::BeamEmitterYellowNorth
        : color == BeamColor::Blue ? TileType::BeamEmitterBlueNorth
        : color == BeamColor::Pink ? TileType::BeamEmitterPinkNorth
        : color == BeamColor::Orange ? TileType::BeamEmitterOrangeNorth
                                    : TileType::BeamEmitterGreenNorth;
    return static_cast<TileType>(
        static_cast<uint32_t>(north) + quarterTurns % 4U);
}

[[nodiscard]] constexpr std::string_view beamColorName(BeamColor color)
{
    switch (color) {
    case BeamColor::Green: return "green";
    case BeamColor::Orange: return "orange";
    case BeamColor::Pink: return "pink";
    case BeamColor::Blue: return "blue";
    case BeamColor::Yellow: return "yellow";
    case BeamColor::Red: return "red";
    }
    return "green";
}

[[nodiscard]] constexpr std::optional<BeamColor> beamColorFromName(std::string_view name)
{
    if (name == "green") return BeamColor::Green;
    if (name == "orange") return BeamColor::Orange;
    if (name == "pink") return BeamColor::Pink;
    if (name == "blue") return BeamColor::Blue;
    if (name == "yellow") return BeamColor::Yellow;
    if (name == "red") return BeamColor::Red;
    return std::nullopt;
}

// The two kinds of mirror share everything but what Activate does: only a
// magic mirror reflects organic units. tileTypeIsMirror is true of both.
[[nodiscard]] constexpr bool tileTypeIsMagicMirror(TileType tile)
{
    return tile >= TileType::MagicMirrorNorthWest &&
        tile <= TileType::MagicMirrorSouthEast;
}

[[nodiscard]] constexpr bool tileTypeIsPlainMirror(TileType tile)
{
    return tile >= TileType::PlainMirrorNorthWest &&
        tile <= TileType::PlainMirrorSouthEast;
}

// The mirror of the other kind facing the same corner. Any other tile is
// returned as it is, as is a mirror already of the kind asked for.
[[nodiscard]] constexpr TileType magicMirrorTileFor(TileType tile)
{
    return tileTypeIsPlainMirror(tile)
        ? static_cast<TileType>(
              static_cast<uint32_t>(TileType::MagicMirrorNorthWest) +
              static_cast<uint32_t>(tile) -
              static_cast<uint32_t>(TileType::PlainMirrorNorthWest))
        : tile;
}

[[nodiscard]] constexpr TileType plainMirrorTileFor(TileType tile)
{
    return tileTypeIsMagicMirror(tile)
        ? static_cast<TileType>(
              static_cast<uint32_t>(TileType::PlainMirrorNorthWest) +
              static_cast<uint32_t>(tile) -
              static_cast<uint32_t>(TileType::MagicMirrorNorthWest))
        : tile;
}

[[nodiscard]] constexpr bool tileTypeIsGate(TileType tile)
{
    return tile == TileType::Gate || tile == TileType::EnemyGate;
}

inline constexpr Vec3 enemyGateColor { 1.0f, 0.025f, 0.68f };

[[nodiscard]] constexpr bool tileTypeIsCrystal(TileType t) { return t == TileType::Crystal || t == TileType::SkippingCrystal; }
[[nodiscard]] constexpr bool tileTypeIsSkippingStone(TileType t) { return t == TileType::RoundRock || t == TileType::SkippingCrystal; }
[[nodiscard]] constexpr bool tileTypeIsStone(TileType t) { return t == TileType::Rock || tileTypeIsSkippingStone(t) || t == TileType::Crystal; }

inline constexpr std::size_t groundRockVariantCount = 10;
inline constexpr std::size_t wallStoneVariantCount = 8;
inline constexpr std::size_t cliffWallVariantCount = 2;
inline constexpr std::size_t hedgeWallVariantCount = 4;
inline constexpr std::size_t sandstoneWallVariantCount = 4;
inline constexpr std::size_t basaltWallVariantCount = 4;
inline constexpr std::size_t mossyRuinWallVariantCount = 4;
inline constexpr std::size_t logPalisadeWallVariantCount = 4;
inline constexpr std::size_t adobeWallVariantCount = 4;
inline constexpr std::size_t stackedSlateWallVariantCount = 4;
inline constexpr std::size_t iceBlockWallVariantCount = 4;
inline constexpr std::size_t packedSnowWallVariantCount = 4;

[[nodiscard]] constexpr bool tileTypeIsWaterStream(TileType tile)
{
    return tile >= TileType::StreamUp && tile <= TileType::StreamLeft;
}

[[nodiscard]] constexpr bool tileTypeIsWater(TileType tile)
{
    return tile == TileType::Water || tileTypeIsWaterStream(tile);
}

// Clockwise turns from a northward-flowing stream.
[[nodiscard]] constexpr std::optional<uint32_t> waterStreamOrientationQuarterTurns(TileType tile)
{
    return tileTypeIsWaterStream(tile)
        ? std::optional<uint32_t>(static_cast<uint32_t>(tile) -
              static_cast<uint32_t>(TileType::StreamUp))
        : std::nullopt;
}

[[nodiscard]] constexpr bool tileTypeIsCliffWall(TileType tile)
{
    return tile == TileType::CliffWall || tile == TileType::CliffWall02;
}

[[nodiscard]] constexpr uint32_t cliffWallVariantFor(TileType tile)
{
    return tile == TileType::CliffWall02 ? 1U : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsHedgeWall(TileType tile)
{
    return tile >= TileType::HedgeWall && tile <= TileType::HedgeWall04;
}

[[nodiscard]] constexpr uint32_t hedgeWallVariantFor(TileType tile)
{
    return tileTypeIsHedgeWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::HedgeWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsSandstoneWall(TileType tile)
{
    return tile >= TileType::SandstoneWall && tile <= TileType::SandstoneWall04;
}

[[nodiscard]] constexpr uint32_t sandstoneWallVariantFor(TileType tile)
{
    return tileTypeIsSandstoneWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::SandstoneWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsBasaltWall(TileType tile)
{
    return tile >= TileType::BasaltWall && tile <= TileType::BasaltWall04;
}

[[nodiscard]] constexpr uint32_t basaltWallVariantFor(TileType tile)
{
    return tileTypeIsBasaltWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::BasaltWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsMossyRuinWall(TileType tile)
{
    return tile >= TileType::MossyRuinWall && tile <= TileType::MossyRuinWall04;
}

[[nodiscard]] constexpr uint32_t mossyRuinWallVariantFor(TileType tile)
{
    return tileTypeIsMossyRuinWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::MossyRuinWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsLogPalisadeWall(TileType tile)
{
    return tile >= TileType::LogPalisadeWall && tile <= TileType::LogPalisadeWall04;
}

[[nodiscard]] constexpr uint32_t logPalisadeWallVariantFor(TileType tile)
{
    return tileTypeIsLogPalisadeWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::LogPalisadeWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsAdobeWall(TileType tile)
{
    return tile >= TileType::AdobeWall && tile <= TileType::AdobeWall04;
}

[[nodiscard]] constexpr uint32_t adobeWallVariantFor(TileType tile)
{
    return tileTypeIsAdobeWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::AdobeWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsStackedSlateWall(TileType tile)
{
    return tile >= TileType::StackedSlateWall && tile <= TileType::StackedSlateWall04;
}

[[nodiscard]] constexpr uint32_t stackedSlateWallVariantFor(TileType tile)
{
    return tileTypeIsStackedSlateWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::StackedSlateWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsIceBlockWall(TileType tile)
{
    return tile >= TileType::IceBlockWall && tile <= TileType::IceBlockWall04;
}

[[nodiscard]] constexpr uint32_t iceBlockWallVariantFor(TileType tile)
{
    return tileTypeIsIceBlockWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::IceBlockWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsPackedSnowWall(TileType tile)
{
    return tile >= TileType::PackedSnowWall && tile <= TileType::PackedSnowWall04;
}

[[nodiscard]] constexpr uint32_t packedSnowWallVariantFor(TileType tile)
{
    return tileTypeIsPackedSnowWall(tile)
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::PackedSnowWall)
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsWall(TileType tile)
{
    return tileTypeIsCliffWall(tile) || tileTypeIsHedgeWall(tile) ||
        tileTypeIsSandstoneWall(tile) || tileTypeIsBasaltWall(tile) ||
        tileTypeIsMossyRuinWall(tile) || tileTypeIsLogPalisadeWall(tile) ||
        tileTypeIsAdobeWall(tile) || tileTypeIsStackedSlateWall(tile) ||
        tileTypeIsIceBlockWall(tile) || tileTypeIsPackedSnowWall(tile) || tile == TileType::Wall ||
        (tile >= TileType::WallStone02 && tile <= TileType::WallStone08);
}

[[nodiscard]] constexpr uint32_t wallStoneVariantFor(TileType tile)
{
    return tile >= TileType::WallStone02 && tile <= TileType::WallStone08
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::WallStone02) + 1U
        : 0U;
}

[[nodiscard]] constexpr bool tileTypeIsGround(TileType tile)
{
    return tile == TileType::Ground ||
        (tile >= TileType::GroundRock02 && tile <= TileType::GroundRock10);
}

[[nodiscard]] constexpr uint32_t groundRockVariantFor(TileType tile)
{
    return tile >= TileType::GroundRock02 && tile <= TileType::GroundRock10
        ? static_cast<uint32_t>(tile) - static_cast<uint32_t>(TileType::GroundRock02) + 1U
        : 0U;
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
    // Characters, crystal items and turrets share eligibility for organic-only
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
    TileTypeDefinition { TileType::Decorative, 'D', "Decorative Block", { 0.32f, 0.58f, 0.48f, 1.0f } },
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
    heroStartDefinition(CharacterType::Druid, '\x07', { 0.35f, 0.72f, 0.28f, 1.0f }),
    wardrobeDefinition(CharacterType::Druid, '\x08'),
    wardrobeDefinition(CharacterType::Ranger, '\x06'),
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
};

[[nodiscard]] const std::array<TileTypeDefinition, tileTypeCount>& tileTypeDefinitions();
[[nodiscard]] char tileTypeToChar(TileType type);
[[nodiscard]] std::optional<TileType> charToTileType(char character);
[[nodiscard]] std::string_view tileTypeName(TileType type);
// UI labels may differ from the unique names used by assets and saved data.
// The mirrors are one such case: a magic mirror is stored as "Mirror ..."
// and shown as "Magic Mirror ...", and a plain one is stored as
// "Plain Mirror ..." and shown as "Mirror ...".
[[nodiscard]] std::string_view tileTypeDisplayName(TileType type);
// tileTypeDisplayName() in the active language, for anything a player
// reads. The two above stay English: files, developer tools and tests name
// tiles by them. Defined in Localization.cpp, beside the registry it reads.
[[nodiscard]] std::string_view tileTypeLocalizedName(TileType type);
// Clockwise visual turns. Directional tiles encode their orientation in the
// tile type; other tiles retain their type and can use authored rotation data.
[[nodiscard]] TileType rotateTileType(TileType type, int quarterTurns);
// Inverse of tileTypeName; empty for unknown names.
[[nodiscard]] std::optional<TileType> tileTypeFromName(std::string_view name);
[[nodiscard]] TileProperty tileTypeProperties(TileType type);
[[nodiscard]] bool tileTypeHasProperty(TileType type, TileProperty property);
[[nodiscard]] bool tileTypeIsOrganic(TileType type);
// Pressure plates, rotators and Ends: see TileProperty::Plate.
[[nodiscard]] bool tileTypeIsPlate(TileType type);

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
// Clockwise turns from the north-edge button model, which faces south inward.
[[nodiscard]] std::optional<uint32_t> buttonOrientationQuarterTurns(TileType type);
[[nodiscard]] constexpr bool tileTypeIsLever(TileType type)
{
    return type >= TileType::LeverNorth && type <= TileType::LeverWest;
}
// Clockwise turns from the north-edge lever model, which faces south inward.
[[nodiscard]] std::optional<uint32_t> leverOrientationQuarterTurns(TileType type);
// Sources that drive linked devices: occupancy for pressure, Activate for
// button pulses and persistent lever toggles.
[[nodiscard]] constexpr bool tileTypeIsSignalSource(TileType type)
{
    return type == TileType::PressurePlate || tileTypeIsButton(type) || tileTypeIsLever(type);
}
// What may stand on a plate, including when a board is authored that way:
// every unit that occupies a board cell (heroes, rocks, ice, turrets,
// enemies) and mirrors.
[[nodiscard]] bool tileTypeCanStandOnPlate(TileType type);
// Valid authored overlays, including a gate over any rail piece.
[[nodiscard]] bool tileTypeCanCoverSurface(TileType occupant, TileType surface);
[[nodiscard]] bool tileTypeOccupiesBoardCell(TileType type);
[[nodiscard]] bool tileTypeIsSolidBlock(TileType type);
[[nodiscard]] bool tileTypeSupportsEntity(TileType type);
[[nodiscard]] bool tileTypeAllowsEntity(TileType type);
// Thin floor-level tiles drawn as flat slabs; currently exactly the plates.
[[nodiscard]] bool tileTypeIsSurfaceEntity(TileType type);
[[nodiscard]] bool tileTypeIsConveyor(TileType type);
// Either kind of mirror: see tileTypeIsMagicMirror.
[[nodiscard]] bool tileTypeIsMirror(TileType type);
[[nodiscard]] bool tileTypeIsTurret(TileType type);
[[nodiscard]] constexpr bool tileTypeIsRobot(TileType type)
{
    return type >= TileType::RobotNorth && type <= TileType::RobotWest;
}
// Clockwise turns from north, matching the robot's initial travel heading.
[[nodiscard]] std::optional<uint32_t> robotOrientationQuarterTurns(TileType type);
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
// Clockwise turns from the south-facing lectern model.
[[nodiscard]] std::optional<uint32_t> lecternOrientationQuarterTurns(TileType type);
// Movable non-character units represented by GameState::Movable.
[[nodiscard]] bool tileTypeIsMovableObject(TileType type);
[[nodiscard]] bool tileTypeIsDecorative(TileType type);
[[nodiscard]] bool tileTypeIsRotator(TileType type);
[[nodiscard]] inline bool tileTypeIsLockPlate(TileType type)
{
    return type == TileType::LockPlate;
}
[[nodiscard]] bool tileTypeIsElevator(TileType type);
[[nodiscard]] bool tileTypeIsRail(TileType type);
[[nodiscard]] bool tileTypeIsRailStop(TileType type);
[[nodiscard]] bool tileTypeIsMinecart(TileType type);
// Gameplay pieces that benefit from a readable silhouette. Terrain, water,
// decorative blocks and passive rail pieces stay unoutlined.
[[nodiscard]] inline bool tileTypeHasInteractionOutline(TileType type)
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
[[nodiscard]] constexpr bool tileTypeIsFence(TileType type)
{
    return type >= TileType::FenceNorth && type <= TileType::FenceWest;
}

[[nodiscard]] constexpr GridPosition fenceEdgeOffset(TileType type)
{
    switch (type) {
    case TileType::FenceNorth: return { 0, -1 };
    case TileType::FenceEast: return { 1, 0 };
    case TileType::FenceSouth: return { 0, 1 };
    case TileType::FenceWest: return { -1, 0 };
    default: return {};
    }
}

[[nodiscard]] constexpr bool tileTypeIsPortal(TileType type)
{
    return type >= TileType::PortalNorth && type <= TileType::PortalWest;
}
// The edge normal points out of the owning tile; the active front faces in.
[[nodiscard]] constexpr GridPosition portalEdgeOffset(TileType type)
{
    switch (type) {
    case TileType::PortalNorth: return { 0, -1 };
    case TileType::PortalEast: return { 1, 0 };
    case TileType::PortalSouth: return { 0, 1 };
    case TileType::PortalWest: return { -1, 0 };
    default: return {};
    }
}
// N/E/S/W connector bits used to validate and traverse a rail system.
inline constexpr uint8_t railNorth = 1U << 0U;
inline constexpr uint8_t railEast = 1U << 1U;
inline constexpr uint8_t railSouth = 1U << 2U;
inline constexpr uint8_t railWest = 1U << 3U;
[[nodiscard]] uint8_t railConnectionMask(TileType type);
// Clockwise turns from the north-south straight or north-east corner model.
[[nodiscard]] std::optional<uint32_t> railOrientationQuarterTurns(TileType type);
// Signed quarter turns one activation applies: +1 clockwise, -1
// counter-clockwise (seen from above). Empty for every other tile.
[[nodiscard]] std::optional<int> rotatorQuarterTurns(TileType type);
[[nodiscard]] bool tileTypeAffectsCameraFit(TileType type);
// Clockwise quarter-turns from the north-west-facing model orientation.
[[nodiscard]] std::optional<uint32_t> mirrorOrientationQuarterTurns(TileType type);
[[nodiscard]] Vec4 tileColor(TileType type, bool isActive = true);

[[nodiscard]] constexpr bool tileTypeDefinitionsContainCharacter(char character)
{
    for (const TileTypeDefinition& definition : tileTypeDefinitionTable) {
        if (definition.character == character) {
            return true;
        }
    }

    return false;
}

[[nodiscard]] constexpr bool tileTypeDefinitionsAreOneToOne()
{
    std::array<bool, tileTypeCount> seenTypes {};

    for (std::size_t i = 0; i < tileTypeDefinitionTable.size(); ++i) {
        const auto typeIndex = static_cast<std::size_t>(tileTypeDefinitionTable[i].type);
        if (typeIndex >= tileTypeCount || seenTypes[typeIndex]) {
            return false;
        }
        seenTypes[typeIndex] = true;

        for (std::size_t j = i + 1; j < tileTypeDefinitionTable.size(); ++j) {
            if (tileTypeDefinitionTable[i].character == tileTypeDefinitionTable[j].character) {
                return false;
            }
        }
    }

    for (bool seenType : seenTypes) {
        if (!seenType) {
            return false;
        }
    }

    return true;
}

static_assert(tileTypeDefinitionsAreOneToOne(), "TileType definitions must map one-to-one with unique characters.");

} // namespace sokoban
