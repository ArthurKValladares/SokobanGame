#include "engine/MakerSession.hpp"

#include "engine/OverworldSplatTiling.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <unordered_set>
#include <utility>

namespace sokoban {
namespace {

Puzzle::GroundSplat defaultSplat()
{
    return {
        .name = "Ground",
        .base = std::string(groundSplatBaseTextureName),
        .detail = std::string(groundSplatDetailTextureName),
        .mask = std::string(groundSplatMapTextureName),
    };
}

GroundBlendMask blankMask(const PuzzleEditor& editor)
{
    return GroundBlendMask::fromImage(
        SplatCanvas::createForBoard(editor.documentWidth(), editor.documentHeight()).toImage());
}

uint32_t assignmentColorKey(Vec3 color)
{
    return static_cast<uint32_t>(std::lround(color.x * 255)) << 16 |
        static_cast<uint32_t>(std::lround(color.y * 255)) << 8 |
        static_cast<uint32_t>(std::lround(color.z * 255));
}

} // namespace

bool MakerSession::addGroundSplat()
{
    endStroke();
    if (!GroundBlendMask::supportsBoardDimensions(editor_.documentWidth(), editor_.documentHeight())) {
        status_ = tr(MakerText::ThisBoardExceedsTheBlendMask);
        return false;
    }
    auto splat = editor_.selectedGroundSplat() ? *editor_.selectedGroundSplat() : defaultSplat();
    const auto& maps = editor_.groundSplats();
    splat.name = "Ground";
    for (unsigned suffix = 2; std::ranges::find(maps, splat.name, &Puzzle::GroundSplat::name) != maps.end(); ++suffix)
        splat.name = "Ground " + std::to_string(suffix);
    uint32_t color = 0x40bf59;
    while (std::ranges::any_of(maps, [color](const auto& map) { return assignmentColorKey(map.color) == color; }))
        color = (color + 0x9e3779) & 0xffffff;
    splat.color = { static_cast<float>((color >> 16) & 255) / 255,
        static_cast<float>((color >> 8) & 255) / 255, static_cast<float>(color & 255) / 255 };
    splat.paintedMask = blankMask(editor_);
    return addGroundSplat(std::move(splat));
}

bool MakerSession::addGroundSplat(Puzzle::GroundSplat splat)
{
    endStroke();
    editor_.clearStatus();
    return finishEditorEdit(editor_.addGroundSplat(std::move(splat)));
}

bool MakerSession::updateGroundSplat(std::size_t index, const Puzzle::GroundSplat& splat)
{
    endStroke();
    editor_.clearStatus();
    return finishEditorEdit(editor_.updateGroundSplat(index, splat));
}

bool MakerSession::removeGroundSplat(std::size_t index)
{
    endStroke();
    editor_.clearStatus();
    return finishEditorEdit(editor_.removeGroundSplat(index));
}

void MakerSession::selectGroundSplat(std::size_t index)
{
    endStroke();
    editor_.selectGroundSplat(index);
}

void MakerSession::setGroundAssignmentPainting(bool enabled)
{
    endStroke();
    if (enabled) {
        placingTileDecoration_ = false;
        randomTileVariation_ = false;
        setTool(Tool::Paint);
    }
    editor_.setGroundAssignmentPainting(enabled);
}

void MakerSession::setShowGroundAssignmentColors(bool enabled)
{
    editor_.showGroundAssignmentColors() = enabled;
}

bool MakerSession::resetGroundMask()
{
    endStroke();
    const auto* selected = editor_.selectedGroundSplat();
    if (!selected) return addGroundSplat();
    if (!GroundBlendMask::supportsBoardDimensions(editor_.documentWidth(), editor_.documentHeight())) {
        status_ = tr(MakerText::ThisBoardExceedsTheBlendMask);
        return false;
    }
    auto splat = *selected;
    splat.paintedMask = blankMask(editor_);
    return updateGroundSplat(static_cast<std::size_t>(selected - editor_.groundSplats().data()), splat);
}

std::optional<GridPosition3> MakerSession::groundPaintCell(GridPosition3 cell) const
{
    GridPosition3 local = cell;
    const auto* layers = &editor_.documentLayers();
    if (overworld_) {
        const auto address = overworldCell(cell);
        if (!address || !address->screen) return std::nullopt;
        layers = &overworldDefinition(address->screen)->layers;
        local = address->local;
    }
    if (local.x < 0 || local.y < 0 || std::cmp_greater_equal(local.x, editor_.documentWidth()) ||
        std::cmp_greater_equal(local.y, editor_.documentHeight())) return std::nullopt;
    const int top = static_cast<int>(layers->size()) - 1;
    const bool locked = editor_.layerLocked();
    int z = locked ? static_cast<int>(editor_.activeLayer()) : std::min(cell.z, top);
    if (z > top) return std::nullopt;
    for (; z >= 0; --z) {
        const auto tile = charToTileType((*layers)[z][local.y][local.x]).value_or(TileType::Air);
        if (tileTypeHasSplatTop(tile)) return GridPosition3 { cell.x, cell.y, z };
        if (locked || tile != TileType::Air) break;
    }
    return std::nullopt;
}

bool MakerSession::beginGroundMaskStroke(Vec2 position, const SplatCanvas::Brush& brush,
    const GroundMaskLoader& load)
{
    endStroke();
    if (!GroundBlendMask::supportsBoardDimensions(editor_.documentWidth(), editor_.documentHeight())) {
        status_ = tr(MakerText::ThisBoardExceedsTheBlendMask);
        return false;
    }
    if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(brush.radiusTiles) || brush.radiusTiles <= 0 || brush.radiusTiles > 64 ||
        !std::isfinite(brush.opacity) || !std::isfinite(brush.hardness)) return false;
    status_.clear();
    const auto implicit = defaultSplat();
    const auto* selected = editor_.selectedGroundSplat();
    const auto selectedIndex = selected
        ? static_cast<std::size_t>(selected - editor_.groundSplats().data()) : 0;
    const auto& active = selected ? *selected : implicit;
    auto& stroke = maskStroke_.emplace();
    stroke.load = load;
    stroke.brush = brush;
    stroke.maps.push_back({ .screen = currentScreen_, .mapIndex = selectedIndex, .splat = active });
    if (overworld_) {
        const auto origin = currentScreenSlot();
        for (const auto& screen : overworld_->layout.screens) {
            if (screen.id == currentScreen_) continue;
            const auto& splats = overworldDefinition(screen.id)->groundSplats;
            const std::span<const Puzzle::GroundSplat> palette = splats.empty()
                ? std::span(&implicit, 1) : std::span(splats);
            const auto* map = matchingGroundSplat(palette, active);
            if (!map) continue;
            const Vec2 offset {
                static_cast<float>(screen.slot.x - origin.x) * static_cast<float>(editor_.documentWidth()),
                static_cast<float>(screen.slot.y - origin.y) * static_cast<float>(editor_.documentHeight()),
            };
            stroke.maps.push_back({ .screen = screen.id, .mapIndex = static_cast<std::size_t>(map - palette.data()),
                .origin = offset, .splat = *map });
        }
    }
    (void)continueGroundMaskStroke(position);
    return groundMaskStrokeActive();
}

bool MakerSession::continueGroundMaskStroke(std::optional<Vec2> position)
{
    if (!maskStroke_) return false;
    auto& stroke = *maskStroke_;
    if (!position || !std::isfinite(position->x) || !std::isfinite(position->y)) {
        stroke.last.reset();
        return false;
    }
    const auto previous = stroke.last.value_or(*position);
    if (stroke.last && previous == *position) return false;
    const float radius = stroke.brush.radiusTiles;
    const auto width = editor_.documentWidth();
    const auto height = editor_.documentHeight();
    bool changed = false;
    try {
        for (auto& map : stroke.maps) {
            const Vec2 from = previous - map.origin;
            const Vec2 to = *position - map.origin;
            if (std::max(from.x, to.x) + radius <= 0 || std::min(from.x, to.x) - radius >= static_cast<float>(width) ||
                std::max(from.y, to.y) + radius <= 0 || std::min(from.y, to.y) - radius >= static_cast<float>(height))
                continue;
            if (!map.canvas) {
                if (map.splat.paintedMask) {
                    map.canvas = SplatCanvas::fromImage(map.splat.paintedMask.image());
                } else if (stroke.load) {
                    if (const auto image = stroke.load(map.splat.mask))
                        map.canvas = SplatCanvas::fromImage(*image);
                }
                if (!map.canvas) throw std::runtime_error("Could not load blend mask " + map.splat.mask + ".");
                map.canvas->resizeToBoard(width, height);
                map.canvas->beginStroke();
            }
            if (!map.canvas->stampLine(from, to, stroke.brush)) continue;
            auto preview = std::ranges::find(stroke.previews, map.screen, &GroundMaskTarget::screen);
            auto mask = GroundBlendMask::fromImage(map.canvas->toImage());
            if (preview == stroke.previews.end())
                stroke.previews.push_back({ map.screen, map.mapIndex, std::move(mask) });
            else
                preview->mask = std::move(mask);
            changed = true;
        }
    } catch (const std::exception& error) {
        status_ = error.what();
        maskStroke_.reset();
        strokeChanged_ = false;
        return false;
    }
    stroke.last = position;
    strokeChanged_ |= changed;
    return changed;
}

std::span<const MakerSession::GroundMaskTarget> MakerSession::groundMaskTargets() const
{
    return maskStroke_ ? std::span<const GroundMaskTarget>(maskStroke_->previews)
                       : std::span<const GroundMaskTarget>{};
}

std::size_t MakerSession::changedMaskBytes(const OverworldState& before, const OverworldState& after)
{
    const bool archiveChanged = before.archivedScreens != after.archivedScreens;
    const auto images = [archiveChanged](const OverworldState& state) {
        std::unordered_set<const ImageData*> unique;
        const auto addMasks = [&](const auto& components) {
            for (const auto& screen : components)
                for (const auto& map : screen.definition->groundSplats)
                    if (map.paintedMask)
                        unique.insert(&map.paintedMask.image());
        };
        addMasks(state.components);
        if (archiveChanged) addMasks(*state.archivedScreens);
        return unique;
    };
    const auto oldImages = images(before);
    const auto newImages = images(after);
    const auto difference = [](const auto& from, const auto& to) {
        std::size_t bytes = 0;
        for (const auto* image : from)
            if (!to.contains(image)) bytes += image->rgba.size();
        return bytes;
    };
    // An undo keeps the old mask alive, and a redo keeps the new one alive.
    // Unchanged tiles and layouts share all their mask storage.
    return std::max(difference(oldImages, newImages), difference(newImages, oldImages));
}

bool MakerSession::finishGroundMaskStroke()
{
    auto previews = std::move(maskStroke_->previews);
    maskStroke_.reset();
    strokeChanged_ = false;
    if (previews.empty()) return false;
    auto before = overworld_;
    for (auto& target : previews) {
        if (!overworld_) {
            auto splat = editor_.groundSplats().empty() ? defaultSplat() : editor_.groundSplats().at(target.mapIndex);
            splat.paintedMask = std::move(target.mask);
            return editor_.groundSplats().empty() ? addGroundSplat(std::move(splat)) : updateGroundSplat(target.mapIndex, splat);
        }
        auto definition = *overworldDefinition(target.screen);
        if (definition.groundSplats.empty()) definition.groundSplats.push_back(defaultSplat());
        definition.groundSplats.at(target.mapIndex).paintedMask = std::move(target.mask);
        (void)updateOverworldDefinition(target.screen, std::move(definition));
    }
    recordOverworldChange(std::move(*before));
    restoreCurrentOverworldScreen();
    return true;
}

} // namespace sokoban
