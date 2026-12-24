#include "engine/MakerSession.hpp"

#include "engine/LinkColors.hpp"
#include "engine/OverworldSplatTiling.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace sokoban {
namespace {

GroundBlendMask blankMask(const PuzzleEditor& editor)
{
    return GroundBlendMask::fromImage(
        SplatCanvas::createForBoard(editor.documentWidth(), editor.documentHeight()).toImage());
}

bool finite(Vec2 value)
{
    return std::isfinite(value.x) && std::isfinite(value.y);
}

} // namespace

bool MakerSession::groundMaskFitsBoard() const
{
    return GroundBlendMask::supportsBoardDimensions(editor_.documentWidth(), editor_.documentHeight());
}

bool MakerSession::addGroundSplat()
{
    endStroke();
    if (!groundMaskFitsBoard()) return refuse(MakerText::ThisBoardExceedsTheBlendMask);
    auto splat = editor_.selectedGroundSplat() ? *editor_.selectedGroundSplat() : PuzzleEditor::defaultGroundSplat();
    const auto& maps = editor_.groundSplats();
    splat.name = "Ground";
    for (unsigned suffix = 2; contains(maps, splat.name, &Puzzle::GroundSplat::name); ++suffix)
        splat.name = "Ground " + std::to_string(suffix);
    linkColors::Keys colors;
    for (const auto& map : maps) colors.insert(linkColors::key(map.color));
    splat.color = linkColors::unusedFrom(0x40bf59, colors);
    splat.paintedMask = blankMask(editor_);
    return addGroundSplat(std::move(splat));
}

bool MakerSession::addGroundSplat(Puzzle::GroundSplat splat)
{
    return editBoard([&] { return editor_.addGroundSplat(std::move(splat)); });
}

bool MakerSession::updateGroundSplat(std::size_t index, const Puzzle::GroundSplat& splat)
{
    return editBoard([&] { return editor_.updateGroundSplat(index, splat); });
}

bool MakerSession::removeGroundSplat(std::size_t index)
{
    return editBoard([&] { return editor_.removeGroundSplat(index); });
}

void MakerSession::selectGroundSplat(std::size_t index)
{
    endStroke();
    editor_.selectGroundSplat(index);
}

void MakerSession::setGroundAssignmentPainting(bool enabled)
{
    endStroke();
    if (enabled) startTool(Tool::Paint);
    editor_.setGroundAssignmentPainting(enabled);
}

void MakerSession::setShowGroundAssignmentColors(bool enabled)
{
    editor_.showGroundAssignmentColors() = enabled;
}

bool MakerSession::resetGroundMask()
{
    endStroke();
    const auto selected = editor_.selectedGroundSplatIndex();
    if (!selected) return addGroundSplat();
    if (!groundMaskFitsBoard()) return refuse(MakerText::ThisBoardExceedsTheBlendMask);
    auto splat = editor_.groundSplats()[*selected];
    splat.paintedMask = blankMask(editor_);
    return updateGroundSplat(*selected, splat);
}

std::optional<GridPosition3> MakerSession::groundPaintCell(GridPosition3 cell) const
{
    GridPosition3 local = cell;
    const auto* layers = &editor_.documentLayers();
    if (overworld_) {
        const auto address = screenCell(cell);
        if (!address) return std::nullopt;
        layers = &overworldDefinition(address->screen)->layers;
        local = address->local;
    }
    const bool locked = editor_.layerLocked();
    if (locked) local.z = static_cast<int>(editor_.activeLayer());
    if (!editor_.overBoard(local)) return std::nullopt;
    for (int z = std::min(local.z, static_cast<int>(layers->size())); z >= 0; --z) {
        const TileType tile = Puzzle::authoredTile(*layers, { local.x, local.y, z });
        if (tileTypeHasSplatTop(tile)) return GridPosition3 { cell.x, cell.y, z };
        if (locked || tile != TileType::Air) break;
    }
    return std::nullopt;
}

bool MakerSession::beginGroundMaskStroke(Vec2 position, const SplatCanvas::Brush& brush,
    const GroundMaskLoader& load)
{
    endStroke();
    if (!groundMaskFitsBoard()) return refuse(MakerText::ThisBoardExceedsTheBlendMask);
    if (!finite(position) || !std::isfinite(brush.radiusTiles) || brush.radiusTiles <= 0 ||
        brush.radiusTiles > 64 || !std::isfinite(brush.opacity) || !std::isfinite(brush.hardness)) return false;
    status_.clear();
    const auto implicit = PuzzleEditor::defaultGroundSplat();
    const auto* selected = editor_.selectedGroundSplat();
    const auto& active = selected ? *selected : implicit;
    auto& stroke = maskStroke_.emplace();
    stroke.load = load;
    stroke.brush = brush;
    stroke.maps.push_back({ .screen = currentScreen_,
        .mapIndex = editor_.selectedGroundSplatIndex().value_or(0), .splat = active });
    if (overworld_) {
        const auto origin = currentScreenSlot();
        for (const auto& screen : overworld_->layout.screens) {
            if (screen.id == currentScreen_) continue;
            const auto& splats = overworldDefinition(screen.id)->groundSplats;
            const std::span<const Puzzle::GroundSplat> palette = splats.empty()
                ? std::span(&implicit, 1) : std::span(splats);
            const auto* map = matchingGroundSplat(palette, active);
            if (!map) continue;
            stroke.maps.push_back({ .screen = screen.id, .mapIndex = static_cast<std::size_t>(map - palette.data()),
                .origin = toVec2(overworldLayout().screenOrigin(screen.slot, origin)), .splat = *map });
        }
    }
    (void)continueGroundMaskStroke(position);
    return groundMaskStrokeActive();
}

bool MakerSession::continueGroundMaskStroke(std::optional<Vec2> position)
{
    if (!maskStroke_) return false;
    auto& stroke = *maskStroke_;
    if (!position || !finite(*position)) {
        stroke.last.reset();
        return false;
    }
    if (stroke.last == position) return false;
    const Vec2 previous = stroke.last.value_or(*position);
    bool changed = false;
    try {
        for (auto& map : stroke.maps) {
            if (!stampGroundMask(map, previous - map.origin, *position - map.origin)) continue;
            auto mask = GroundBlendMask::fromImage(map.canvas->toImage());
            if (auto* preview = findIn(stroke.previews, map.screen, &GroundMaskTarget::screen))
                preview->mask = std::move(mask);
            else
                stroke.previews.push_back({ map.screen, map.mapIndex, std::move(mask) });
            changed = true;
        }
    } catch (const std::exception& error) {
        maskStroke_.reset();
        strokeChanged_ = false;
        return refuse(error.what());
    }
    stroke.last = position;
    strokeChanged_ |= changed;
    return changed;
}

bool MakerSession::stampGroundMask(GroundMaskCanvas& map, Vec2 from, Vec2 to)
{
    const auto& brush = maskStroke_->brush;
    const auto width = editor_.documentWidth();
    const auto height = editor_.documentHeight();
    const auto misses = [radius = brush.radiusTiles](float a, float b, uint32_t length) {
        return std::max(a, b) + radius <= 0 || std::min(a, b) - radius >= static_cast<float>(length);
    };
    if (misses(from.x, to.x, width) || misses(from.y, to.y, height)) return false;
    if (!map.canvas) {
        if (map.splat.paintedMask) {
            map.canvas = SplatCanvas::fromImage(map.splat.paintedMask.image());
        } else if (maskStroke_->load) {
            if (const auto image = maskStroke_->load(map.splat.mask)) map.canvas = SplatCanvas::fromImage(*image);
        }
        if (!map.canvas) throw std::runtime_error("Could not load blend mask " + map.splat.mask + ".");
        map.canvas->resizeToBoard(width, height);
        map.canvas->beginStroke();
    }
    return map.canvas->stampLine(from, to, brush);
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
    if (!overworld_) {
        // A puzzle has one target: the selected map, or the one it is drawn
        // with while it has none.
        auto& target = previews.front();
        const auto& maps = editor_.groundSplats();
        auto splat = maps.empty() ? PuzzleEditor::defaultGroundSplat() : maps.at(target.mapIndex);
        splat.paintedMask = std::move(target.mask);
        return maps.empty() ? addGroundSplat(std::move(splat)) : updateGroundSplat(target.mapIndex, splat);
    }
    auto before = *overworld_;
    for (auto& target : previews) {
        auto definition = *overworldDefinition(target.screen);
        if (definition.groundSplats.empty()) definition.groundSplats.push_back(PuzzleEditor::defaultGroundSplat());
        definition.groundSplats.at(target.mapIndex).paintedMask = std::move(target.mask);
        updateOverworldDefinition(target.screen, std::move(definition));
    }
    recordOverworldChange(std::move(before));
    restoreCurrentOverworldScreen();
    return true;
}

} // namespace sokoban
