#include "engine/EditorParts.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/Lookup.hpp"
#include "engine/PathText.hpp"
#include "engine/TileTypes.hpp"

#include <fstream>
#include <stdexcept>
#include <string>

namespace sokoban::editorParts {

std::vector<std::string> emptyLayer(int width, int height, TileType fill)
{
    return std::vector<std::string>(static_cast<std::size_t>(height),
        std::string(static_cast<std::size_t>(width), tileTypeToChar(fill)));
}

Puzzle::LayerRows newBoard(int width, int height, GridPosition hero)
{
    Puzzle::LayerRows layers { emptyLayer(width, height, TileType::Ground), emptyLayer(width, height) };
    layers[1][static_cast<std::size_t>(hero.y)][static_cast<std::size_t>(hero.x)] = tileTypeToChar(TileType::Rogue);
    return layers;
}

bool containsPlayer(const Puzzle::Definition& definition)
{
    const char player = tileTypeToChar(TileType::Player);
    return std::ranges::any_of(definition.layers, [&](const auto& layer) {
        return std::ranges::any_of(layer, [&](const std::string& row) { return contains(row, player); });
    });
}

bool removePlayer(Puzzle::Definition& definition)
{
    bool changed = false;
    authored::forEachCell(definition.layers, [&](GridPosition3 cell, char& symbol) {
        if (symbol != tileTypeToChar(TileType::Player)) return;
        eraseAt(definition.tileRotations, cell);
        eraseAt(definition.objectLinks, cell);
        const auto* covered = recordAt(definition.plates, cell);
        symbol = tileTypeToChar(covered ? covered->tile : TileType::Air);
        eraseAt(definition.plates, cell);
        changed = true;
    });
    return changed;
}

void assignGroundRock(Puzzle::Definition& definition, GridPosition3 cell, std::optional<GroundRock> rock)
{
    auto& paint = definition.groundPaint;
    const auto* splat = Puzzle::groundSplatAt(definition.groundSplats, paint, cell);
    if (rock && rock->sameLook(splat ? splat->rock() : GroundRock {})) rock.reset();
    if (rock && rock->body == GroundBodySet::Classic) rock->color = defaultGroundRockColor;
    const auto found = std::ranges::find(paint, cell, &Puzzle::GroundPaint::cell);
    if (found == paint.end()) {
        if (rock) paint.push_back({ .cell = cell, .splat = {}, .rock = rock });
    } else if (rock || !found->splat.empty()) {
        found->rock = rock;
    } else {
        paint.erase(found);
    }
}

bool remapGroundSplat(std::vector<Puzzle::GroundSplat>& splats,
    const std::optional<Puzzle::GroundSplat>& before, const Puzzle::GroundSplat& after)
{
    if (!before) {
        if (!splats.empty()) return false;
        splats.push_back(after);
        return true;
    }
    if (before->mask == after.mask) return false;
    bool changed = false;
    for (Puzzle::GroundSplat& splat : splats) {
        if (splat.name != before->name || splat.base != before->base || splat.detail != before->detail ||
            splat.mask != before->mask || splat.texture2 != before->texture2 ||
            splat.texture3 != before->texture3) continue;
        splat.mask = after.mask;
        changed = true;
    }
    return changed;
}

void writeBoard(const std::filesystem::path& path, std::string_view contents)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.close();
    if (!file) throw std::runtime_error("cannot write board " + pathText(path));
}

void writeBoard(const std::filesystem::path& path, const Puzzle::Definition& definition)
{
    writeBoard(path, Puzzle::fileText(Puzzle::serializeDefinition(definition)));
}

} // namespace sokoban::editorParts
