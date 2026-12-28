#include "engine/TileTypes.hpp"

#include "engine/Lookup.hpp"

#include <bit>

namespace sokoban {
namespace {

// Where in the table each board symbol is defined. Tiles and symbols are asked
// for in every cell of every frame, so neither searches the table.
constexpr uint8_t undefined = 0xff;
static_assert(tileTypeCount <= undefined);

constexpr auto definitionByCharacter = [] {
    std::array<uint8_t, 256> positions {};
    positions.fill(undefined);
    for (std::size_t i = 0; i < tileTypeCount; ++i) {
        positions[static_cast<unsigned char>(tileTypeDefinitionTable[i].character)] = static_cast<uint8_t>(i);
    }
    return positions;
}();

const TileTypeDefinition* definitionFor(TileType type)
{
    const auto index = static_cast<std::size_t>(type);
    return index < tileTypeCount ? &tileTypeDefinitionTable[index] : nullptr;
}

} // namespace

char tileTypeToChar(TileType type)
{
    const auto* definition = definitionFor(type);
    return definition ? definition->character : '\0';
}

std::optional<TileType> charToTileType(char character)
{
    const uint8_t position = definitionByCharacter[static_cast<unsigned char>(character)];
    return position == undefined ? std::nullopt
                                 : std::optional { tileTypeDefinitionTable[position].type };
}

std::string_view tileTypeName(TileType type)
{
    const auto* definition = definitionFor(type);
    return definition ? definition->name : "Unknown";
}

std::string_view tileTypeDisplayName(TileType type)
{
    switch (type) {
    case TileType::MagicMirrorNorthWest: return "Magic Mirror North-West";
    case TileType::MagicMirrorNorthEast: return "Magic Mirror North-East";
    case TileType::MagicMirrorSouthWest: return "Magic Mirror South-West";
    case TileType::MagicMirrorSouthEast: return "Magic Mirror South-East";
    case TileType::PlainMirrorNorthWest: return "Mirror North-West";
    case TileType::PlainMirrorNorthEast: return "Mirror North-East";
    case TileType::PlainMirrorSouthWest: return "Mirror South-West";
    case TileType::PlainMirrorSouthEast: return "Mirror South-East";
    case TileType::PlainMirrorUpNorth: return "Mirror Up North";
    case TileType::PlainMirrorUpEast: return "Mirror Up East";
    case TileType::PlainMirrorUpSouth: return "Mirror Up South";
    case TileType::PlainMirrorUpWest: return "Mirror Up West";
    case TileType::PlainMirrorDownNorth: return "Mirror Down North";
    case TileType::PlainMirrorDownEast: return "Mirror Down East";
    case TileType::PlainMirrorDownSouth: return "Mirror Down South";
    case TileType::PlainMirrorDownWest: return "Mirror Down West";
    default: return tileTypeName(type);
    }
}

std::optional<TileType> tileTypeFromName(std::string_view name)
{
    // What files call some tiles, beside the names in the table.
    struct Alias {
        std::string_view name;
        TileType type;
    };
    static constexpr std::array aliases {
        Alias { "Rogue", TileType::Rogue },
        Alias { "Wardrobe Rogue", TileType::WardrobeRogue },
        Alias { "Portal", TileType::PortalNorth },
        Alias { "Fence", TileType::FenceNorth },
        Alias { "Lectern", TileType::LecternSouth },
        Alias { "Button", TileType::ButtonNorth },
        Alias { "Lever", TileType::LeverNorth },
        Alias { "Robot", TileType::RobotNorth },
        Alias { "LilyPad", TileType::LilyPad },
        Alias { "Lilypad", TileType::LilyPad },
    };
    if (const auto* alias = findIn(aliases, name, &Alias::name)) return alias->type;
    if (const auto* definition = findIn(tileTypeDefinitionTable, name, &TileTypeDefinition::name))
        return definition->type;
    return std::nullopt;
}

uint8_t railConnectionMask(TileType type)
{
    switch (type) {
    case TileType::RailStraightNorthSouth:
    case TileType::RailStopNorthSouth:
        return railNorth | railSouth;
    case TileType::RailStraightEastWest:
    case TileType::RailStopEastWest:
        return railEast | railWest;
    case TileType::RailCornerNorthEast: return railNorth | railEast;
    case TileType::RailCornerSouthEast: return railSouth | railEast;
    case TileType::RailCornerSouthWest: return railSouth | railWest;
    case TileType::RailCornerNorthWest: return railNorth | railWest;
    default: return 0;
    }
}

uint8_t railDirection(TileType rail, uint8_t direction)
{
    const uint8_t mask = railConnectionMask(rail);
    if (mask == 0 || ((mask >> direction) & 1) != 0) return direction;
    return static_cast<uint8_t>(std::countr_zero(mask));
}

Vec4 tileColor(TileType type, bool isActive)
{
    const auto* definition = definitionFor(type);
    return !definition ? Vec4 { 1.0f, 0.0f, 1.0f, 1.0f }
        : isActive     ? definition->activeColor
                       : definition->inactiveColor;
}

} // namespace sokoban
