#include "engine/TileThumbnailPaths.hpp"

#include "engine/TileTypes.hpp"

#include <cctype>
#include <string_view>

namespace sokoban::tileThumbnails {
namespace {

// "Conveyor Up" -> "conveyor_up", so the files sort readably and are safe on
// every filesystem.
[[nodiscard]] std::string slug(std::string_view name)
{
    std::string result;
    result.reserve(name.size());
    for (const char character : name) {
        if (std::isalnum(static_cast<unsigned char>(character)) != 0) {
            result.push_back(static_cast<char>(
                std::tolower(static_cast<unsigned char>(character))));
        } else if (!result.empty() && result.back() != '_') {
            result.push_back('_');
        }
    }
    while (!result.empty() && result.back() == '_') {
        result.pop_back();
    }
    return result;
}

} // namespace

std::string assetPathFor(TileType tile)
{
    // Retain the existing thumbnail for the original south-facing stand.
    if (tile == TileType::LecternSouth) {
        return "custom/thumbnails/tile_lectern.png";
    }
    // The original button is the north placement; keep its existing icon path.
    if (tile == TileType::ButtonNorth) {
        return "custom/thumbnails/tile_button.png";
    }
    return "custom/thumbnails/tile_" + slug(tileTypeName(tile)) + ".png";
}

std::string assetPathFor(GroundBodySet rock)
{
    if (rock == GroundBodySet::Classic) return {};
    return "custom/thumbnails/rock_" + std::string(groundBodySetKey(rock)) + ".png";
}

bool shouldBake(TileType tile)
{
    return tile != TileType::Air;
}

} // namespace sokoban::tileThumbnails
