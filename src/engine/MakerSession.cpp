#include "engine/MakerSession.hpp"

#include "engine/EditorInteraction.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

PuzzleEditor::LinkEndpointKind connectionTargetKind(
    PuzzleEditor::LinkEndpointKind kind)
{
    using Kind = PuzzleEditor::LinkEndpointKind;
    if (kind == Kind::Source) return Kind::Device;
    if (kind == Kind::Device) return Kind::Source;
    if (kind == Kind::GateColor) return Kind::Device;
    return kind;
}

bool compatibleConnectionKinds(
    PuzzleEditor::LinkEndpointKind first,
    PuzzleEditor::LinkEndpointKind second)
{
    using Kind = PuzzleEditor::LinkEndpointKind;
    return second == connectionTargetKind(first) ||
        (first == Kind::Device && second == Kind::GateColor);
}

// Painting an elevator can add headroom to one screen. The composed board
// must still fit, including an adjacent slot created by the current stroke.
uint64_t overworldLayerCapacity(const OverworldLayout& layout, OverworldSlot slot)
{
    int left = slot.x, right = slot.x, top = slot.y, bottom = slot.y;
    for (const auto& screen : layout.screens) {
        left = std::min(left, screen.slot.x);
        right = std::max(right, screen.slot.x);
        top = std::min(top, screen.slot.y);
        bottom = std::max(bottom, screen.slot.y);
    }
    const auto width = static_cast<int64_t>(right) - left + 1;
    const auto height = static_cast<int64_t>(bottom) - top + 1;
    if (width > OverworldLayout::maxSlotSpan || height > OverworldLayout::maxSlotSpan)
        return 0;
    const uint64_t cells = static_cast<uint64_t>(width * height) *
        layout.screenWidth * layout.screenHeight;
    return OverworldLayout::maxComposedCells / cells;
}

Puzzle::Definition emptyOverworldComponent(
    uint32_t width,
    uint32_t height,
    std::size_t depth = 2,
    std::optional<uint32_t> water = std::nullopt)
{
    Puzzle::Definition definition;
    definition.character = CharacterType::Lorekeeper;
    definition.waterLayer = water;
    definition.layers.assign(
        depth,
        std::vector<std::string>(
            height, std::string(width, tileTypeToChar(TileType::Air))));
    return definition;
}

int floorDivide(int value, int divisor)
{
    return value / divisor - (value % divisor < 0 ? 1 : 0);
}

int positiveRemainder(int value, int divisor)
{
    const int remainder = value % divisor;
    return remainder < 0 ? remainder + divisor : remainder;
}

bool hasOverworldPlayer(const Puzzle::Definition& definition)
{
    return std::ranges::any_of(definition.layers, [](const auto& rows) {
        return std::ranges::any_of(rows, [](const std::string& row) {
            return row.find(tileTypeToChar(TileType::Player)) !=
                std::string::npos;
        });
    });
}

struct ValidationTile {
    enum class Kind : uint8_t {
        Other,
        Portal,
        Player,
        Hero,
        SignalSource,
        Device
    };
    TileType type = TileType::Air;
    Kind kind = Kind::Other;
};

ValidationTile::Kind validationTileKind(TileType tile)
{
    using Kind = ValidationTile::Kind;
    if (tileTypeIsPortal(tile)) return Kind::Portal;
    if (tile == TileType::Player) return Kind::Player;
    if (tileTypeIsPlayerStart(tile)) return Kind::Hero;
    if (tileTypeIsSignalSource(tile)) return Kind::SignalSource;
    if (tile == TileType::Gate || tileTypeIsPiston(tile) || tileTypeIsRotator(tile) ||
        tileTypeIsLockPlate(tile) || tileTypeIsMinecart(tile))
        return Kind::Device;
    return Kind::Other;
}

const std::array<ValidationTile, 256>& validationTiles()
{
    static const auto tiles = [] {
        std::array<ValidationTile, 256> result {};
        for (const auto& tile : tileTypeDefinitions()) {
            result[static_cast<unsigned char>(tile.character)] = {
                tile.type, validationTileKind(tile.type)
            };
        }
        return result;
    }();
    return tiles;
}

struct WiringRecords {
    std::span<const Puzzle::Gate> gates;
    std::span<const Puzzle::Rotator> rotators;
    std::span<const Puzzle::LockPlate> lockPlates;
    std::span<const Puzzle::Minecart> minecarts;
    std::span<const Puzzle::Piston> pistons;
};

std::string_view wiringTileName(TileType tile)
{
    if (tile == TileType::PressurePlate) return tr(MakerText::PressurePlate);
    if (tileTypeIsButton(tile)) return tr(MakerText::Button);
    if (tileTypeIsLever(tile)) return tr(MakerText::Lever);
    if (tileTypeIsRotator(tile)) return tr(MakerText::RotatorPlate);
    return tileTypeLocalizedName(tile);
}

uint32_t portalColorKey(Vec3 color)
{
    const auto byte = [](float value) {
        return static_cast<uint32_t>(std::lround(value * 255.0f));
    };
    return (byte(color.x) << 16) | (byte(color.y) << 8) | byte(color.z);
}

Vec3 nextUnusedPortalColor(const std::set<uint32_t>& used)
{
    constexpr uint32_t rgbMask = 0xffffff;
    uint32_t rgb = 0x53b6d1;
    while (used.contains(rgb))
        rgb = (rgb + 0x9e3779) & rgbMask;
    return {
        static_cast<float>((rgb >> 16) & 0xff) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xff) / 255.0f,
        static_cast<float>(rgb & 0xff) / 255.0f,
    };
}

std::string reconcileRestoredScreen(
    const OverworldDraftOverride& active,
    OverworldDefinitionOverride& restored)
{
    auto& definition = restored.definition;
    std::string adjustments;
    const auto note = [&adjustments](std::string_view sentence) {
        adjustments += ' ';
        adjustments += sentence;
    };
    const bool activeStart =
        std::ranges::any_of(active.definitions, [](const auto& component) {
            return hasOverworldPlayer(component.definition);
        });
    if (activeStart && PuzzleEditor::removeOverworldPlayer(definition))
        note(tr(MakerText::KeptTheExistingLorekeeperStart));

    const auto water = active.definitions.front().definition.waterLayer;
    if (definition.waterLayer != water) {
        definition.waterLayer = water;
        if (water && *water >= definition.layers.size()) {
            definition.layers.resize(
                static_cast<std::size_t>(*water) + 1,
                std::vector<std::string>(
                    active.layout->screenHeight,
                    std::string(
                        active.layout->screenWidth,
                        tileTypeToChar(TileType::Air))));
        }
        note(tr(MakerText::UsedTheCurrentMapSWater));
    }

    std::set<std::pair<OverworldScreenId, uint32_t>> selectors;
    std::map<uint32_t, std::size_t> livePortalCounts;
    for (const auto& component : active.definitions) {
        for (const auto& selector : component.definition.selectors)
            selectors.emplace(component.screen, selector.id);
        for (const auto& portal : component.definition.portals)
            if (portal.overworldPair) ++livePortalCounts[portal.overworldPair];
    }
    for (const auto& selector : definition.selectors)
        selectors.emplace(restored.screen, selector.id);
    std::size_t missing = 0;
    for (auto& selector : definition.selectors)
        missing += std::erase_if(
            selector.prerequisites,
            [&](const Puzzle::SelectorRef& prerequisite) {
                return !selectors.contains(
                    { prerequisite.screen, prerequisite.id });
            });
    if (missing == 1)
        note(tr(MakerText::RemovedOneMissingSelectorPrerequisite));
    else if (missing > 1)
        note(
            trn(MakerText::RemovedMissingPrerequisites,
                static_cast<long long>(missing)));

    // An archived ID can already be a complete pair in the current map.
    // Preserve live links and keep any archived partners local to this screen.
    std::map<uint32_t, std::size_t> restoredCounts;
    std::set<uint32_t> colors;
    for (const auto& portal : definition.portals) {
        colors.insert(portalColorKey(portal.color));
        if (portal.overworldPair) ++restoredCounts[portal.overworldPair];
    }
    std::map<uint32_t, Vec3> localColors;
    bool unmatched = false;
    for (auto& portal : definition.portals) {
        if (!portal.overworldPair) continue;
        const auto pair = portal.overworldPair;
        const auto total = livePortalCounts[pair] + restoredCounts[pair];
        if (total > 2 && livePortalCounts[pair]) {
            auto [color, inserted] = localColors.try_emplace(pair);
            if (inserted) {
                color->second = nextUnusedPortalColor(colors);
                colors.insert(portalColorKey(color->second));
            }
            portal.overworldPair = 0;
            portal.scope = 0;
            portal.color = color->second;
            unmatched |= restoredCounts[pair] != 2;
        } else {
            unmatched |= total != 2;
        }
    }
    if (!localColors.empty()) note(tr(MakerText::KeptTheCurrentMapSPortal));
    if (unmatched) note(tr(MakerText::UseConnectToPairUnmatchedPortals));
    return adjustments;
}

template <typename Record>
std::optional<std::size_t> recordIndex(
    const std::vector<Record>& records,
    GridPosition3 cell)
{
    const auto found = std::ranges::find(records, cell, &Record::cell);
    if (found == records.end()) return std::nullopt;
    return static_cast<std::size_t>(found - records.begin());
}

} // namespace

MakerSession::MakerSession()
{
    editor_.enableExplicitLinkEditing();
    editor_.newDocument(defaultDraftWidth, defaultDraftHeight, false);
    const auto historyLimits = editor_.historyLimits();
    editor_.setHistoryLimits({ .maxRecords = 0 });
    (void)editor_.beginStroke();
    editor_.eraseCell({ 0, 0, 1 });
    editor_.setCell({ 1, 3, 1 }, TileType::Rogue);
    editor_.setCell({ 3, 3, 1 }, TileType::Rock);
    editor_.setCell({ 7, 3, 1 }, TileType::End);
    editor_.setCell({ 3, 2, 1 }, TileType::Wall);
    editor_.setCell({ 4, 2, 1 }, TileType::Wall);
    editor_.setCell({ 5, 2, 1 }, TileType::Wall);
    editor_.setCell({ 5, 3, 1 }, TileType::Wall);
    editor_.endStroke();
    editor_.setHistoryLimits(historyLimits);
    editor_.setSelectedTile(TileType::Wall);
    editor_.markDraftSaved();
}

void MakerSession::setTool(Tool tool)
{
    if ((tool == Tool::ConnectSelectors && !overworld()) ||
        (tool == Tool::PasteArea && !hasClipboard()))
        return;
    endStroke();
    status_.clear();
    if (tool != tool_) {
        clearLinkSelection();
        clearPuzzleSelectorSource();
        cancelMove();
    }
    cancelMeshPlacement();
    placingSelector_ = false;
    editor_.setGroundAssignmentPainting(false);
    tool_ = tool;
    if (tool != Tool::Paint && tool != Tool::Erase)
        placingTileDecoration_ = false;
    if (placingTileDecoration_) {
        if (tool == Tool::Erase)
            editor_.cancelDecorationPlacement();
        else
            editor_.setTileDecorationBrush(editor_.tileDecorationBrush());
    } else {
        editor_.setTool(PuzzleEditor::Tool::Tiles);
    }
}

void MakerSession::selectTile(TileType tile)
{
    if (overworld() && tile == TileType::End) {
        status_ = tr(MakerText::EndTilesAreOnlyAvailableIn);
        return;
    }
    placingTileDecoration_ = false;
    randomTileVariation_ = false;
    if (tile == TileType::Air) {
        setTool(Tool::Erase);
        return;
    }
    setTool(
        tool_ == Tool::SelectArea || tool_ == Tool::FloodFill ? tool_
                                                              : Tool::Paint);
    editor_.setSelectedTile(
        overworld() && tileTypeIsPlayerStart(tile) ? TileType::Player : tile);
}

void MakerSession::setRandomTileVariation(bool enabled)
{
    endStroke();
    const auto* group = editorTilePalette::groupFor(editor_.selectedTile());
    randomTileVariation_ = enabled && !placingTileDecoration_ && group &&
        group->count > 1 && !group->rotationOnly &&
        editorTilePalette::isTerrain(editor_.selectedTile());
}

void MakerSession::setSelectedGroundRock(GroundRock rock)
{
    endStroke();
    editor_.setSelectedGroundRock(rock);
}

bool MakerSession::applyGroundRockEverywhere()
{
    const TileType tile = editor_.selectedTile();
    if (!tileTypeHasSplatTop(tile)) return false;
    endStroke();
    const bool changed = finishEditorEdit(editor_.applySelectedGroundRock(!tileTypeIsGround(tile)));
    status_ = tr(changed ? MakerText::ChangedPlacedRock : MakerText::PlacedTilesAlreadyHaveThisRock);
    return changed;
}

bool MakerSession::randomizeVariations(VariationTarget target, std::optional<uint32_t> seed)
{
    endStroke();
    switch (target) {
    case VariationTarget::Rocks: return finishEditorEdit(editor_.randomizeRocks(seed));
    case VariationTarget::Walls: return finishEditorEdit(editor_.randomizeWalls(seed));
    case VariationTarget::Fences: return finishEditorEdit(editor_.randomizeFences(seed));
    }
    return false;
}

void MakerSession::advanceRandomTileVariation()
{
    if (!randomTileVariation_) return;
    const auto* group = editorTilePalette::groupFor(editor_.selectedTile());
    if (!group || group->count < 2 || group->rotationOnly ||
        !editorTilePalette::isTerrain(editor_.selectedTile())) {
        randomTileVariation_ = false;
        return;
    }
    const auto variants = group->variants();
    const auto selected = std::ranges::find(variants, editor_.selectedTile());
    if (selected == variants.end()) return;
    std::uniform_int_distribution<std::size_t> step(1, variants.size() - 1);
    const auto next = (static_cast<std::size_t>(selected - variants.begin()) +
                       step(tileVariationRandom_)) %
        variants.size();
    const auto turns = editor_.selectedTileQuarterTurns();
    editor_.setSelectedTile(variants[next]);
    editor_.rotateSelectedTile(static_cast<int>(turns));
}

bool MakerSession::paintRandomRegionCells(std::span<const GridPosition3> cells)
{
    if (!editor_.beginStroke()) return false;
    for (const auto cell : cells) {
        if (editor_.paintCell(cell)) advanceRandomTileVariation();
    }
    return editor_.endStroke();
}

void MakerSession::selectTileDecoration(TileDecorations::Brush brush)
{
    setTool(Tool::Paint);
    clearSelection();
    clearTileInspection();
    editor_.clearDecorationSelection();
    placingTileDecoration_ = true;
    randomTileVariation_ = false;
    editor_.setTileDecorationBrush(brush);
}

void MakerSession::enterDecorationTool(PuzzleEditor::Tool tool)
{
    placingTileDecoration_ = false;
    randomTileVariation_ = false;
    setTool(Tool::Paint);
    clearSelection();
    clearTileInspection();
    cancelMove();
    editor_.setTool(tool);
    if (editor_.placingDecoration()) editor_.cancelDecorationPlacement(true);
    clearMismatchedDecorationSelection();
}

void MakerSession::clearMismatchedDecorationSelection()
{
    const auto* selected = editor_.selectedDecoration();
    if (selected && editor_.decorationToolActive() &&
        TileDecorations::isTileDecoration(selected->model) !=
            (editor_.tool() == PuzzleEditor::Tool::TileDecorations))
        editor_.clearDecorationSelection();
}

void MakerSession::selectMeshDecoration(std::string model)
{
    enterMeshDecorationTool();
    editor_.clearDecorationSelection();
    editor_.setSelectedDecorationModel(std::move(model));
}

bool MakerSession::placingMeshDecoration() const
{
    return editor_.tool() == PuzzleEditor::Tool::Decorations && editor_.placingDecoration();
}

void MakerSession::cancelMeshPlacement()
{
    if (placingMeshDecoration()) editor_.cancelDecorationPlacement(true);
}

bool MakerSession::placeMeshDecoration(GridPosition3 surfaceCell)
{
    if (!placingMeshDecoration()) return false;
    endStroke();
    if (overworld_) {
        const auto address = overworldCell(surfaceCell);
        if (!address || !address->screen) return false;
        if (address->screen != currentScreen_) {
            const auto* current = overworldDefinition(address->screen);
            if (editor_.layerLocked() && editor_.activeLayer() >= current->layers.size()) return false;
            auto& neighbor = neighborPreviewEditor(address->screen);
            neighbor.setSelectedDecorationModel(editor_.selectedDecorationModel());
            const auto addition = neighbor.decorationPlacementPreview(address->local);
            if (!addition) return false;
            auto edited = *current;
            edited.decorations.push_back(*addition);
            auto before = *overworld_;
            if (!updateOverworldDefinition(address->screen, std::move(edited))) return false;
            recordOverworldChange(std::move(before));
            status_ = trf(
                MakerText::PlacedDecoration, { { "name", addition->model } });
            return true;
        }
    }
    editor_.clearStatus();
    return finishEditorEdit(editor_.placeDecoration(surfaceCell));
}

bool MakerSession::selectDecoration(std::size_t index)
{
    endStroke();
    editor_.clearStatus();
    if (!editor_.selectDecoration(index)) {
        status_ = editor_.status();
        return false;
    }
    if (editor_.placingDecoration()) editor_.cancelDecorationPlacement(true);
    placingTileDecoration_ = false;
    placingSelector_ = false;
    randomTileVariation_ = false;
    editor_.setGroundAssignmentPainting(false);
    tool_ = Tool::Paint;
    status_.clear();
    return true;
}

void MakerSession::clearDecorationSelection()
{
    endStroke();
    editor_.clearDecorationSelection();
}

bool MakerSession::updateSelectedDecoration(const Puzzle::Decoration& decoration)
{
    endStroke();
    editor_.clearStatus();
    return finishEditorEdit(editor_.updateSelectedDecoration(decoration));
}

bool MakerSession::duplicateSelectedDecoration()
{
    endStroke();
    editor_.clearStatus();
    return finishEditorEdit(editor_.duplicateSelectedDecoration());
}

bool MakerSession::deleteSelectedDecoration()
{
    endStroke();
    editor_.clearStatus();
    const bool changed = editor_.deleteSelectedDecoration();
    clearMismatchedDecorationSelection();
    return finishEditorEdit(changed);
}

bool MakerSession::beginSelectedDecorationTransform()
{
    if (editor_.transformingSelectedDecoration()) return false;
    endStroke();
    editor_.clearStatus();
    const bool started = editor_.beginSelectedDecorationTransform();
    status_ = editor_.status();
    return started;
}

bool MakerSession::previewSelectedDecorationTransform(const Puzzle::Decoration& decoration)
{
    const bool changed = editor_.previewSelectedDecorationTransform(decoration);
    status_ = editor_.status();
    return changed;
}

bool MakerSession::endSelectedDecorationTransform(bool commit)
{
    const bool changed = editor_.selectedDecorationTransformChanged();
    if (!editor_.endSelectedDecorationTransform(commit)) return false;
    if (commit && changed) updateUnsavedChanges();
    status_ = editor_.status();
    return true;
}

bool MakerSession::finishEditorEdit(bool changed)
{
    if (changed) updateUnsavedChanges();
    status_ = editor_.status();
    return changed;
}

bool MakerSession::selectRecentTile(std::size_t slot)
{
    if (!editor_.selectRecentTile(slot)) return false;
    placingTileDecoration_ = false;
    randomTileVariation_ = false;
    setTool(
        tool_ == Tool::SelectArea || tool_ == Tool::FloodFill ? tool_
                                                              : Tool::Paint);
    status_ = editor_.status();
    return true;
}

bool MakerSession::pickTile(GridPosition3 cell)
{
    endStroke();
    cancelMove();
    if (overworld()) {
        const auto target = overworldCell(cell);
        if (!target || target->screen == 0) return false;
        if (target->screen != currentScreen_) {
            PuzzleEditor neighbor;
            const auto& definition = *overworldDefinition(target->screen);
            if (editor_.layerLocked() &&
                editor_.activeLayer() >= definition.layers.size())
                return false;
            neighbor.loadOverworldDraft(definition, target->screen);
            neighbor.setLayerLocked(editor_.layerLocked());
            neighbor.setActiveLayer(static_cast<int>(editor_.activeLayer()));
            const auto tile = neighbor.pickTile(target->local);
            if (!tile) return false;
            selectTile(*tile);
            editor_.rotateSelectedTile(
                static_cast<int>(neighbor.selectedTileQuarterTurns()) -
                static_cast<int>(editor_.selectedTileQuarterTurns()));
            if (tileTypeHasSplatTop(*tile)) editor_.setSelectedGroundRock(neighbor.selectedGroundRock());
            status_ = neighbor.status();
            return true;
        }
        cell = target->local;
    }
    const bool picked = editor_.pickTile(cell).has_value();
    if (picked) {
        placingTileDecoration_ = false;
        randomTileVariation_ = false;
        setTool(Tool::Paint);
    }
    status_ = editor_.status();
    return picked;
}

void MakerSession::rotateTile()
{
    endStroke();
    status_.clear();
    if (placingTileDecoration_) {
        editor_.rotateTileDecorationBrush();
        if (tool_ == Tool::Erase) editor_.cancelDecorationPlacement();
    } else {
        editor_.rotateSelectedTile();
    }
}

void MakerSession::stepLayer(int delta)
{
    endStroke();
    status_.clear();
    const uint32_t previous = editor_.activeLayer();
    editor_.setActiveLayer(static_cast<int>(editor_.activeLayer()) + delta);
    if (editor_.activeLayer() != previous) clearSelection();
}

void MakerSession::toggleLayerLock()
{
    endStroke();
    editor_.toggleLayerLock();
    status_ = editor_.status();
}

bool MakerSession::selectLayer(uint32_t layer)
{
    if (layer >= editor_.documentDepth()) return false;
    endStroke();
    status_.clear();
    if (layer == editor_.activeLayer()) return false;
    editor_.setActiveLayer(static_cast<int>(layer));
    clearSelection();
    return true;
}

bool MakerSession::canAddLayer() const
{
    if (editor_.documentDepth() == 0 ||
        !std::cmp_less(
            editor_.documentDepth(), std::numeric_limits<int>::max())) {
        return false;
    }
    if (!overworld_) return true;

    const auto deepest = std::ranges::max(
                             overworld_->components,
                             {},
                             [](const OverworldComponent& component) {
                                 return component.definition->layers.size();
                             })
                             .definition->layers.size();
    return deepest < overworldLayerCapacity(overworld_->layout, currentScreenSlot());
}

bool MakerSession::acceptLayerGrowth(PuzzleEditor& edited, OverworldSlot slot, uint32_t oldDepth)
{
    if (edited.documentDepth() <= oldDepth ||
        edited.documentDepth() <= overworldLayerCapacity(overworld_->layout, slot))
        return true;
    if (&edited == &editor_)
        editor_.loadOverworldDraft(*overworldDefinition(currentScreen_), currentScreen_);
    status_ = tr(MakerText::AddingALayerWouldExceedThe);
    return false;
}

bool MakerSession::addLayer(bool above)
{
    endStroke();
    if (!canAddLayer()) {
        status_ = tr(MakerText::AddingALayerWouldExceedThe);
        return false;
    }
    cancelMove();
    const uint32_t layer = editor_.activeLayer() + (above ? 1U : 0U);
    if (overworld_) {
        auto water = editor_.waterLayer();
        if (water && *water >= layer) ++*water;
        if (!editOverworldLayers(LayerEdit::Insert, layer, water)) return false;
    } else {
        if (above)
            editor_.addLayerAbove();
        else
            editor_.addLayerBelow();
        updateUnsavedChanges();
    }
    clearSelection();
    clearLinkSelection();
    if (inspectedCell_ && std::cmp_greater_equal(inspectedCell_->z, layer))
        ++inspectedCell_->z;
    status_ =
        above ? tr(MakerText::AddedLayerAbove) : tr(MakerText::AddedLayerBelow);
    return true;
}

bool MakerSession::canDeleteLayer() const
{
    if (!overworld_) return editor_.documentDepth() > 1;
    return std::ranges::any_of(
        overworld_->components, [](const OverworldComponent& component) {
            return component.definition->layers.size() > 1;
        });
}

MakerSession::LayerLoss MakerSession::layerLoss() const
{
    const uint32_t layer = editor_.activeLayer();
    const int z = static_cast<int>(layer);
    const auto floor = static_cast<float>(layer);
    const auto ceiling = floor + 1.0f;
    LayerLoss loss { .water = editor_.waterLayer() == layer };
    const auto count = [&](const Puzzle::LayerRows& layers,
                           const auto& fences,
                           const auto& selectors,
                           const auto& decorations,
                           const auto& elevators) {
        if (layer < layers.size()) {
            const char air = tileTypeToChar(TileType::Air);
            for (const auto& row : layers[layer]) {
                loss.tiles += static_cast<std::size_t>(std::ranges::count_if(
                    row, [&](char tile) { return tile != air; }));
            }
        }
        loss.tiles += static_cast<std::size_t>(std::ranges::count_if(
            fences, [z](const Puzzle::Fence& fence) { return fence.cell.z == z; }));
        loss.selectors += static_cast<std::size_t>(std::ranges::count_if(
            selectors, [&](const Puzzle::PuzzleSelector& selector) {
                return selector.cell.z == z;
            }));
        loss.decorations += static_cast<std::size_t>(std::ranges::count_if(
            decorations, [&](const Puzzle::Decoration& decoration) {
                return decoration.position.z >= floor &&
                    decoration.position.z < ceiling;
            }));
        for (const auto& elevator : elevators) {
            if (elevator.cell.z == z || std::ranges::find(elevator.levels, z) == elevator.levels.end())
                continue;
            ++loss.elevatorStops;
            if (layers.size() == 2) ++loss.tiles;
        }
    };
    if (overworld_) {
        for (const auto& component : overworld_->components) {
            const auto& definition = *component.definition;
            count(
                definition.layers,
                definition.fences,
                definition.selectors,
                definition.decorations,
                definition.elevators);
        }
    } else {
        count(
            editor_.documentLayers(),
            editor_.fences(),
            editor_.selectors(),
            editor_.decorations(),
            editor_.elevators());
    }
    return loss;
}

bool MakerSession::deleteLayer(bool allowLoss)
{
    endStroke();
    if (!canDeleteLayer()) {
        status_ = tr(MakerText::ADraftNeedsAtLeastOne);
        return false;
    }
    if (!allowLoss && layerLoss().any()) {
        status_ = tr(MakerText::ConfirmDeletingThisLayerAndIts);
        return false;
    }
    cancelMove();
    const uint32_t layer = editor_.activeLayer();
    if (overworld_) {
        auto water = editor_.waterLayer();
        if (water == layer)
            water.reset();
        else if (water && *water > layer)
            --*water;
        if (!editOverworldLayers(LayerEdit::Erase, layer, water)) return false;
    } else {
        editor_.deleteActiveLayer();
        updateUnsavedChanges();
    }
    clearSelection();
    clearLinkSelection();
    if (inspectedCell_ && std::cmp_equal(inspectedCell_->z, layer))
        clearTileInspection();
    else if (inspectedCell_ && std::cmp_greater(inspectedCell_->z, layer))
        --inspectedCell_->z;
    status_ = tr(MakerText::DeletedLayer);
    return true;
}

bool MakerSession::setWaterLayer(bool enabled)
{
    endStroke();
    const auto water =
        enabled ? std::optional { editor_.activeLayer() } : std::nullopt;
    if (water == editor_.waterLayer()) return false;
    if (overworld_) {
        if (!editOverworldLayers(
                LayerEdit::Water, editor_.activeLayer(), water))
            return false;
        status_ = water
            ? trf(MakerText::SetOverworldWaterLayer,
                  { { "layer", *water + 1 } })
            : std::string(tr(MakerText::RemovedTheOverworldWaterLayer));
    } else {
        editor_.clearStatus();
        editor_.setWaterLayer(water);
        status_ = editor_.status();
        if (editor_.waterLayer() != water) return false;
        updateUnsavedChanges();
    }
    return true;
}

bool MakerSession::regionContains(GridPosition3 cell) const
{
    return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 &&
        std::cmp_less(cell.x, editor_.documentWidth()) &&
        std::cmp_less(cell.y, editor_.documentHeight()) &&
        std::cmp_less(cell.z, editor_.documentDepth());
}

std::optional<MakerSession::Region> MakerSession::selection() const
{
    if (selection_ &&
        std::cmp_equal(selection_->min.z, editor_.activeLayer()) &&
        regionContains(selection_->min) && regionContains(selection_->max))
        return selection_;
    return std::nullopt;
}

bool MakerSession::selectArea(GridPosition3 anchor, GridPosition3 corner)
{
    const auto layer = static_cast<int>(editor_.activeLayer());
    anchor.z = corner.z = layer;
    if (!regionContains(anchor)) {
        status_ = overworld() ? tr(MakerText::StartTheSelectionOnTheActive)
                              : tr(MakerText::StartTheSelectionOnTheBoard);
        return false;
    }
    endStroke();
    corner.x =
        std::clamp(corner.x, 0, static_cast<int>(editor_.documentWidth()) - 1);
    corner.y =
        std::clamp(corner.y, 0, static_cast<int>(editor_.documentHeight()) - 1);
    selection_ = Region {
        { std::min(anchor.x, corner.x), std::min(anchor.y, corner.y), layer },
        { std::max(anchor.x, corner.x), std::max(anchor.y, corner.y), layer },
    };
    status_ =
        trf(MakerText::SelectedTiles,
            { { "width", selection_->max.x - selection_->min.x + 1 },
              { "height", selection_->max.y - selection_->min.y + 1 } });
    return true;
}

void MakerSession::clearSelection()
{
    selection_.reset();
}

bool MakerSession::fillSelection()
{
    const auto area = selection();
    if (!area) return false;
    endStroke();
    editor_.clearStatus();
    const auto oldDepth = editor_.documentDepth();
    bool changed = false;
    if (randomTileVariation_) {
        std::vector<GridPosition3> cells;
        for (int y = area->min.y; y <= area->max.y; ++y) {
            for (int x = area->min.x; x <= area->max.x; ++x)
                cells.push_back({ x, y, area->min.z });
        }
        changed = paintRandomRegionCells(cells);
    } else {
        changed = editor_.fillRegion(area->min, area->max);
    }
    if (!changed) {
        status_ = editor_.status().empty()
            ? tr(MakerText::SelectionAlreadyMatchesTheBrush)
            : editor_.status();
        return false;
    }
    if (overworld_ && !acceptLayerGrowth(editor_, currentScreenSlot(), oldDepth)) return false;
    commitRegionEdit();
    status_ = tr(MakerText::FilledSelection);
    return true;
}

bool MakerSession::clearSelectionTiles()
{
    const auto area = selection();
    if (!area) return false;
    endStroke();
    editor_.clearStatus();
    if (!editor_.fillRegion(area->min, area->max, true)) {
        status_ = editor_.status().empty() ? tr(MakerText::TheSelectionIsEmpty)
                                           : editor_.status();
        return false;
    }
    commitRegionEdit();
    status_ = tr(MakerText::ClearedSelection);
    return true;
}

bool MakerSession::floodFill(GridPosition3 cell)
{
    cell.z = static_cast<int>(editor_.activeLayer());
    if (!regionContains(cell)) {
        status_ = overworld() ? tr(MakerText::FloodFillStartsOnTheActive)
                              : tr(MakerText::FloodFillStartsOnTheBoard);
        return false;
    }
    endStroke();
    editor_.clearStatus();
    const auto oldDepth = editor_.documentDepth();
    bool changed = false;
    if (randomTileVariation_) {
        const auto kindAt = [&](GridPosition3 position) {
            const auto tile =
                charToTileType(editor_.documentLayers()[position.z][position.y]
                                                       [position.x])
                    .value_or(TileType::Air);
            return tile == TileType::Air &&
                    editor_.waterLayer() == static_cast<uint32_t>(position.z)
                ? TileType::Water
                : tile;
        };
        const auto target = kindAt(cell);
        const auto width = static_cast<std::size_t>(editor_.documentWidth());
        std::vector<bool> visited(width * editor_.documentHeight());
        visited[cell.y * width + cell.x] = true;
        std::vector<GridPosition3> cells { cell };
        constexpr std::array<GridPosition, 4> neighbors { {
            { -1, 0 },
            { 1, 0 },
            { 0, -1 },
            { 0, 1 },
        } };
        for (std::size_t index = 0; index < cells.size(); ++index) {
            const auto current = cells[index];
            for (const auto delta : neighbors) {
                const GridPosition3 adjacent {
                    current.x + delta.x,
                    current.y + delta.y,
                    current.z,
                };
                if (!regionContains(adjacent)) continue;
                const auto mark = adjacent.y * width + adjacent.x;
                if (!visited[mark] && kindAt(adjacent) == target)
                    cells.push_back(adjacent);
                visited[mark] = true;
            }
        }
        changed = paintRandomRegionCells(cells);
    } else {
        changed = editor_.floodFill(cell);
    }
    if (!changed) {
        status_ = editor_.status().empty()
            ? tr(MakerText::ThisAreaAlreadyMatchesTheBrush)
            : editor_.status();
        return false;
    }
    if (overworld_ && !acceptLayerGrowth(editor_, currentScreenSlot(), oldDepth)) return false;
    commitRegionEdit();
    status_ = tr(MakerText::FloodFilledArea);
    return true;
}

bool MakerSession::copySelection()
{
    const auto area = selection();
    if (!area) return false;
    endStroke();
    auto copied = editor_.copyRegion(area->min, area->max);
    if (!copied) return false;
    clipboard_ = std::move(copied);
    status_ = tr(MakerText::CopiedSelection);
    return true;
}

bool MakerSession::cutSelection()
{
    const auto area = selection();
    if (!area) return false;
    endStroke();
    auto copied = editor_.copyRegion(area->min, area->max);
    if (!copied) return false;
    editor_.clearStatus();
    if (editor_.fillRegion(area->min, area->max, true)) {
        commitRegionEdit();
    } else if (!editor_.status().empty()) {
        status_ = editor_.status();
        return false;
    }
    clipboard_ = std::move(copied);
    status_ = tr(MakerText::CutSelection);
    return true;
}

std::optional<MakerSession::Region> MakerSession::pastePreview(
    GridPosition3 origin) const
{
    origin.z = static_cast<int>(editor_.activeLayer());
    if (!clipboard_ || !regionContains(origin) ||
        clipboard_->width >
            editor_.documentWidth() - static_cast<uint32_t>(origin.x) ||
        clipboard_->height >
            editor_.documentHeight() - static_cast<uint32_t>(origin.y))
        return std::nullopt;
    return Region { origin,
                    { origin.x + static_cast<int>(clipboard_->width) - 1,
                      origin.y + static_cast<int>(clipboard_->height) - 1,
                      origin.z } };
}

GridPosition MakerSession::clipboardSize() const
{
    return clipboard_ ? GridPosition { static_cast<int>(clipboard_->width),
                                       static_cast<int>(clipboard_->height) }
                      : GridPosition {};
}

bool MakerSession::pasteSelection(GridPosition3 origin)
{
    if (!clipboard_) return false;
    const auto area = pastePreview(origin);
    if (!area) {
        status_ = overworld() ? tr(MakerText::TheCopiedAreaMustFitOnTheActive)
                              : tr(MakerText::TheCopiedAreaMustFitOnTheBoard);
        return false;
    }
    endStroke();
    editor_.clearStatus();
    if (!editor_.pasteRegion(area->min, *clipboard_)) {
        status_ = editor_.status().empty()
            ? tr(MakerText::TheBoardAlreadyMatchesTheCopied)
            : editor_.status();
        return false;
    }
    commitRegionEdit();
    selection_ = *area;
    status_ = tr(MakerText::PastedSelection);
    return true;
}

std::optional<GridPosition3> MakerSession::moveTarget(GridPosition3 cell) const
{
    const GridPosition3 target = editor_.resolveMoveTarget(cell);
    if (target.x < 0 || target.y < 0 ||
        std::cmp_greater_equal(target.x, editor_.documentWidth()) ||
        std::cmp_greater_equal(target.y, editor_.documentHeight()) ||
        target.z < 0 ||
        std::cmp_greater_equal(target.z, editor_.documentDepth())) {
        return std::nullopt;
    }
    return target;
}

bool MakerSession::moveCell(GridPosition3 cell)
{
    endStroke();
    const auto target = moveTarget(cell);
    if (!target) {
        status_ = tr(MakerText::MoveTargetMustBeWithinThe);
        return false;
    }
    if (!editor_.pendingMove()) {
        const bool selected = editor_.beginMove(*target);
        status_ = editor_.status();
        return selected;
    }
    const bool moved = editor_.moveObject(*target);
    status_ = editor_.status();
    if (moved) updateUnsavedChanges();
    return moved;
}

void MakerSession::cancelMove()
{
    if (editor_.pendingMove()) {
        editor_.cancelMove();
        status_ = editor_.status();
    }
}

bool MakerSession::undo()
{
    endStroke();
    status_.clear();
    if (overworld_) {
        if (overworldUndo_.empty()) return false;
        overworldRedo_.push_back(std::move(*overworld_));
        *overworld_ = std::move(overworldUndo_.back());
        overworldUndo_.pop_back();
        clearPuzzleSelectorSource();
        restoreCurrentOverworldScreen();
        unsavedChanges_ = overworld_->revision != savedOverworldRevision_;
        ++editRevision_;
        return true;
    }
    return stepHistory(&PuzzleEditor::tryUndoEdit);
}

bool MakerSession::stepHistory(bool (PuzzleEditor::*step)())
{
    const auto width = editor_.documentWidth();
    const auto height = editor_.documentHeight();
    if (!(editor_.*step)()) return false;
    if (editor_.documentWidth() != width || editor_.documentHeight() != height) {
        // A resize may have been from the left or top, which renumbers the
        // cells that were selected.
        clearSelection();
        clearTileInspection();
        clearLinkSelection();
    }
    clearMismatchedDecorationSelection();
    updateUnsavedChanges();
    return true;
}

bool MakerSession::redo()
{
    endStroke();
    status_.clear();
    if (overworld_) {
        if (overworldRedo_.empty()) return false;
        overworldUndo_.push_back(std::move(*overworld_));
        *overworld_ = std::move(overworldRedo_.back());
        overworldRedo_.pop_back();
        clearPuzzleSelectorSource();
        restoreCurrentOverworldScreen();
        unsavedChanges_ = overworld_->revision != savedOverworldRevision_;
        ++editRevision_;
        return true;
    }
    return stepHistory(&PuzzleEditor::tryRedoEdit);
}

bool MakerSession::canUndo() const
{
    return overworld_ ? !overworldUndo_.empty() : editor_.canUndo();
}

bool MakerSession::canRedo() const
{
    return overworld_ ? !overworldRedo_.empty() : editor_.canRedo();
}

std::optional<PuzzleEditor::LinkEndpoint> MakerSession::selectedLinkEndpoint()
    const
{
    if (!selectedLinkEndpoint_) return std::nullopt;
    const auto endpoint = *selectedLinkEndpoint_;
    if (overworld() && endpoint.kind == PuzzleEditor::LinkEndpointKind::Portal) {
        if (hasOverworldPortal(endpoint.cell)) return endpoint;
    } else if (editor_.hasLinkEndpoint(endpoint)) {
        return selectedLinkEndpoint_;
    }
    return std::nullopt;
}

bool MakerSession::selectLinkEndpoint(PuzzleEditor::LinkEndpoint endpoint)
{
    const bool exists =
        overworld() && endpoint.kind == PuzzleEditor::LinkEndpointKind::Portal
        ? hasOverworldPortal(endpoint.cell)
        : editor_.hasLinkEndpoint(endpoint);
    if (!exists) return false;
    endStroke();
    status_.clear();
    selectedLinkEndpoint_ = endpoint;
    return true;
}

void MakerSession::clearLinkSelection()
{
    selectedLinkEndpoint_.reset();
}

bool MakerSession::connectCell(GridPosition3 cell)
{
    if (tool_ != Tool::Connect) return false;
    const auto clicked = linkTargetAt(cell);
    if (!clicked) {
        clearLinkSelection();
        status_ = tr(MakerText::SelectASourceDevicePortalMovable);
        return false;
    }
    const auto selected = selectedLinkEndpoint();
    if (clicked == selected) return true;
    if (!selected || !compatibleConnectionKinds(selected->kind, clicked->kind))
        return selectLinkEndpoint(*clicked);
    using Kind = PuzzleEditor::LinkEndpointKind;
    if ((selected->kind == Kind::Source && clicked->kind == Kind::Device) ||
        (selected->kind == Kind::Device && clicked->kind == Kind::Source)) {
        const auto source = selected->kind == Kind::Source ? *selected : *clicked;
        const auto device = selected->kind == Kind::Device ? *selected : *clicked;
        const auto sources = editor_.linkSourcesForDevice(device.cell);
        // An existing wire is a way to inspect its other endpoint. Otherwise
        // clicking a connected button can leave a different device selected
        // when the user chooses Disconnect.
        if (std::ranges::find(sources, source.cell) != sources.end())
            return selectLinkEndpoint(*clicked);
    }
    if (overworld() && clicked->kind == PuzzleEditor::LinkEndpointKind::Portal) {
        (void)connectOverworldPortals(selected->cell, clicked->cell);
        return true;
    }

    editor_.clearStatus();
    if (editor_.connectLinkEndpoints(*selected, *clicked)) {
        updateUnsavedChanges();
        // Keep the starting endpoint selected: a source can drive several
        // devices, and a device can receive several sources.
    }
    status_ = editor_.status();
    return true;
}

std::optional<PuzzleEditor::LinkEndpoint> MakerSession::linkTargetAt(
    GridPosition3 cell) const
{
    const auto selected = selectedLinkEndpoint();
    if (overworld()) {
        const auto address = overworldCell(cell);
        if (!address || address->screen == 0) return std::nullopt;
        const bool onNeighbor = address->screen != currentScreen_;
        using Kind = PuzzleEditor::LinkEndpointKind;
        if ((onNeighbor || (selected && selected->kind == Kind::Portal)) &&
            hasOverworldPortal(cell)) {
            return PuzzleEditor::LinkEndpoint { cell, Kind::Portal };
        }
        if (onNeighbor) return std::nullopt;
    }
    if (selected) {
        const PuzzleEditor::LinkEndpoint gateColor {
            cell, PuzzleEditor::LinkEndpointKind::GateColor
        };
        if (selected->kind == PuzzleEditor::LinkEndpointKind::Device &&
            editor_.hasLinkEndpoint(gateColor)) return gateColor;
        const PuzzleEditor::LinkEndpoint target {
            cell, connectionTargetKind(selected->kind)
        };
        if (editor_.hasLinkEndpoint(target)) return target;
    }
    return editor_.linkEndpointAt(cell);
}

void MakerSession::toggleLinkLayer()
{
    linkLayerIsolated_ = !linkLayerIsolated_;
}

bool MakerSession::assignSelectedLinkGroup(Vec3 color)
{
    const auto endpoint = selectedLinkEndpoint();
    if (!endpoint) return false;
    editor_.clearStatus();
    const bool changed = editor_.assignLinkEndpoint(*endpoint, color);
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::disconnectSelectedLink()
{
    const auto endpoint = selectedLinkEndpoint();
    if (!endpoint) return false;
    if (overworld() &&
        endpoint->kind == PuzzleEditor::LinkEndpointKind::Portal) {
        return disconnectOverworldPortal(endpoint->cell);
    }
    editor_.clearStatus();
    const bool changed = editor_.disconnectLinkEndpoint(*endpoint);
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::createSelectedLinkGroup(std::string name)
{
    const auto endpoint = selectedLinkEndpoint();
    if (!endpoint) return false;
    editor_.clearStatus();
    const bool changed = editor_.createLinkGroup(*endpoint, std::move(name));
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::renameLinkGroup(
    Puzzle::LinkGroupKind kind,
    Vec3 color,
    std::string name)
{
    editor_.clearStatus();
    const bool changed = editor_.setLinkGroupName(kind, color, std::move(name));
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::recolorSelectedLinkGroup(Vec3 color)
{
    const auto endpoint = selectedLinkEndpoint();
    if (!endpoint) return false;
    endStroke();
    if (overworld() &&
        endpoint->kind == PuzzleEditor::LinkEndpointKind::Portal) {
        return recolorOverworldPortals(endpoint->cell, color);
    }
    editor_.clearStatus();
    const bool changed = editor_.recolorLinkGroup(*endpoint, color);
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::inspectTile(GridPosition3 cell)
{
    endStroke();
    if (editor_.layerLocked()) cell.z = static_cast<int>(editor_.activeLayer());
    clearTileInspection();
    if (!tilePropertiesAt(cell, nullptr)) {
        const auto address = overworldCell(cell);
        status_ =
            address && address->screen != 0 && address->screen != currentScreen_
            ? tr(MakerText::SwitchToThatOverworldScreenTo)
            : tr(MakerText::SelectATileToInspectIts);
        return false;
    }
    inspectedCell_ = cell;
    status_.clear();
    return true;
}

std::optional<MakerSession::TileProperties> MakerSession::tileProperties(FrameArena* arena) const
{
    return inspectedCell_ ? tilePropertiesAt(*inspectedCell_, arena) : std::nullopt;
}

std::optional<MakerSession::TileProperties> MakerSession::tilePropertiesAt(
    GridPosition3 cell, FrameArena* arena) const
{
    if (!regionContains(cell)) return std::nullopt;
    const auto glyph = editor_.documentLayers()[cell.z][cell.y][cell.x];
    const auto top = charToTileType(glyph).value_or(TileType::Air);
    TileProperties properties { .cell = cell, .tile = top };
    // At most a selector, a plate, the tile, four fences and water.
    if (arena) properties.stack = FrameArray<TileType>(*arena, 8);
    auto& stack = properties.stack;
    if (recordIndex(editor_.selectors(), cell)) stack.push_back(TileType::Air);

    // Keep the existing device controls first on covered locks and lifts.
    // Everything sharing the cell remains independently selectable.
    const auto plate = editor_.documentPlateAt(cell);
    const bool deviceFirst = plate == TileType::LockPlate || plate == TileType::Elevator;
    if (plate && *plate != top && deviceFirst) stack.push_back(*plate);
    if (top != TileType::Air && !tileTypeIsWater(top)) stack.push_back(top);
    if (plate && *plate != top && !deviceFirst) stack.push_back(*plate);
    const auto& fences = editor_.fences();
    for (const auto side : { TileType::FenceNorth, TileType::FenceEast,
             TileType::FenceSouth, TileType::FenceWest }) {
        const Puzzle::Fence edge { cell, side };
        const auto found = std::ranges::lower_bound(fences, edge.edgeKey(), {}, &Puzzle::Fence::edgeKey);
        if (found != fences.end() && *found == edge) stack.push_back(side);
    }
    // Keep water in the same slot when a stream replaces implicit water
    // underneath a fence.
    if (tileTypeIsWater(top))
        stack.push_back(top);
    else if (top == TileType::Air && editor_.waterLayer() == static_cast<uint32_t>(cell.z))
        stack.push_back(TileType::Water);
    if (stack.empty()) return std::nullopt;

    properties.focus = inspectedFocus_ < stack.size() ? inspectedFocus_ : 0;
    // An edge can change its position in the stack when rotated or undone.
    // Keep following it by excluding the other fences that stayed put.
    if (!otherInspectedFences_.empty()) {
        const auto moved = std::ranges::find_if(stack, [&](TileType side) {
            return tileTypeIsFence(side) &&
                std::ranges::find(otherInspectedFences_, side) == otherInspectedFences_.end();
        });
        if (moved != stack.end()) properties.focus = static_cast<std::size_t>(moved - stack.begin());
    }
    properties.tile = stack[properties.focus];
    const auto tile = properties.tile;
    properties.selector = tile == TileType::Air;
    properties.lectern = tileTypeIsLectern(tile);
    if (properties.selector) return properties;

    properties.variants = editor_.tileVariants(tile, arena);
    if (tileTypeIsFence(tile)) {
        // The opposite side of a shared edge may belong to a different screen.
        const auto removed = std::ranges::remove_if(properties.variants, [&](TileType side) {
            if (side == tile) return false;
            const Puzzle::Fence edge { cell, side };
            if (std::ranges::binary_search(fences, edge.edgeKey(), {}, &Puzzle::Fence::edgeKey))
                return true;
            if (!overworld_) return false;
            const auto offset = fenceEdgeOffset(side);
            const auto neighbor = overworldCell({ cell.x + offset.x, cell.y + offset.y, cell.z }, false);
            if (!neighbor || !neighbor->screen || neighbor->screen == currentScreen_) return false;
            const auto& other = overworldDefinition(neighbor->screen)->fences;
            const Puzzle::Fence opposite { neighbor->local, rotateTileType(side, 2) };
            return std::ranges::find(other, opposite) != other.end();
        });
        properties.variants.erase(removed.begin(), removed.end());
    }
    if (tile == top && rotateTileType(tile, 1) == tile)
        properties.rotationQuarterTurns = editor_.tileRotationQuarterTurns(cell);

    if (const auto gate = recordIndex(editor_.gates(), cell); gate && tileTypeIsGate(tile)) {
        properties.gateStartOpen = editor_.gates()[*gate].startOpen;
    }
    if (const auto lock = recordIndex(editor_.lockPlates(), cell); lock && tileTypeIsLockPlate(tile)) {
        properties.lockPlateStartEnabled =
            editor_.lockPlates()[*lock].startEnabled;
    }
    if (const auto cart = recordIndex(editor_.minecarts(), cell); cart && tileTypeIsMinecart(tile)) {
        properties.minecartDirection =
            editor_.minecarts()[*cart].initialDirection;
        properties.minecartDirectionsMask = railConnectionMask(
            editor_.documentPlateAt(cell).value_or(TileType::Air));
        const auto& route = editor_.minecartRoutesView()[*cart];
        if (route) {
            properties.minecartRoute = MinecartRouteInfo { route->cells.size(),
                                                           route->stops.size(),
                                                           route->loop };
        }
    }
    if (const auto elevator = recordIndex(editor_.elevators(), cell); elevator && tileTypeIsElevator(tile)) {
        const auto& levels = editor_.elevators()[*elevator].levels;
        if (arena) properties.elevatorStops = FrameArray<int>(*arena, levels.size());
        for (const int level : levels) (void)properties.elevatorStops.push_back(level);
    }
    return properties;
}

void MakerSession::clearTileInspection()
{
    inspectedCell_.reset();
    inspectedFocus_ = 0;
    otherInspectedFences_.clear();
}

bool MakerSession::setInspectionFocus(std::size_t focus)
{
    const auto properties = tileProperties();
    if (!properties || focus >= properties->stack.size() || focus == properties->focus) return false;
    inspectedFocus_ = focus;
    otherInspectedFences_.clear();
    status_.clear();
    return true;
}

bool MakerSession::setInspectedTileVariant(TileType tile)
{
    endStroke();
    const auto properties = tileProperties();
    if (!properties || properties->tile == tile ||
        std::ranges::find(properties->variants, tile) == properties->variants.end())
        return false;
    editor_.clearStatus();
    if (!finishEditorEdit(editor_.setTileVariant(properties->cell, properties->tile, tile))) return false;
    if (tileTypeIsFence(tile)) {
        otherInspectedFences_.clear();
        for (const auto side : properties->stack) {
            if (tileTypeIsFence(side) && side != properties->tile)
                otherInspectedFences_.push_back(side);
        }
    }
    return true;
}

bool MakerSession::setInspectedTileRotation(uint32_t quarterTurns)
{
    endStroke();
    const auto properties = tileProperties();
    if (!properties || !properties->rotationQuarterTurns) return false;
    editor_.clearStatus();
    return finishEditorEdit(editor_.setAuthoredTileRotation(properties->cell, quarterTurns));
}

bool MakerSession::setInspectedGateStartOpen(bool startOpen)
{
    endStroke();
    const auto properties = tileProperties();
    if (!properties || !properties->gateStartOpen) return false;
    const auto gate = recordIndex(editor_.gates(), *inspectedCell_);
    if (!gate) return false;
    editor_.clearStatus();
    const bool changed = editor_.setGateStartOpen(*gate, startOpen);
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setInspectedLockPlateStartEnabled(bool startEnabled)
{
    endStroke();
    const auto properties = tileProperties();
    if (!properties || !properties->lockPlateStartEnabled) return false;
    const auto lock = recordIndex(editor_.lockPlates(), *inspectedCell_);
    if (!lock) return false;
    editor_.clearStatus();
    const bool changed = editor_.setLockPlateStartEnabled(*lock, startEnabled);
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setInspectedMinecartDirection(uint8_t direction)
{
    endStroke();
    const auto properties = tileProperties();
    if (!properties || !properties->minecartDirection) return false;
    const auto cart = recordIndex(editor_.minecarts(), *inspectedCell_);
    if (!cart) return false;
    editor_.clearStatus();
    const bool changed = editor_.setMinecartInitialDirection(*cart, direction);
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setElevatorRoute(GridPosition3 cell, std::vector<int> stops)
{
    endStroke();
    const auto elevator = recordIndex(editor_.elevators(), cell);
    if (!elevator) {
        status_ = tr(MakerText::TheSelectedElevatorIsNoLonger);
        return false;
    }
    editor_.clearStatus();
    const bool changed = editor_.setElevatorLevels(*elevator, std::move(stops));
    status_ = editor_.status();
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::newDraft(uint32_t width, uint32_t height)
{
    if (overworld()) return newOverworldDraft(width, height);
    if (width < minDraftDimension || width > maxDraftDimension ||
        height < minDraftDimension || height > maxDraftDimension) {
        status_ =
            trf(MakerText::BoardSizeLimits,
                { { "minimum", minDraftDimension },
                  { "maximum", maxDraftDimension } });
        return false;
    }

    replaceDraft({ .layers = {
        std::vector<std::string>(height, std::string(width, tileTypeToChar(TileType::Ground))),
        std::vector<std::string>(height, std::string(width, tileTypeToChar(TileType::Air))),
    } }, {});
    editor_.setActiveLayer(1);
    status_ = tr(MakerText::CreatedNewDraft);
    return true;
}

bool MakerSession::newOverworldDraft(uint32_t width, uint32_t height)
{
    if (width < minDraftDimension || width > maxDraftDimension ||
        height < minDraftDimension || height > maxDraftDimension) {
        status_ =
            trf(MakerText::OverworldScreenSizeLimits,
                { { "minimum", minDraftDimension },
                  { "maximum", maxDraftDimension } });
        return false;
    }
    auto firstScreen = emptyOverworldComponent(width, height);
    std::ranges::fill(
        firstScreen.layers.front(),
        std::string(width, tileTypeToChar(TileType::Ground)));
    replaceOverworld(
        {
            .layout =
                OverworldLayout {
                    .screenWidth = width,
                    .screenHeight = height,
                    .screens = { { .id = 1, .file = "screen1.scr" } },
                },
            .definitions = { { .screen = 1,
                               .definition = std::move(firstScreen) } },
        },
        {});
    editor_.setActiveLayer(1);
    status_ = tr(MakerText::CreatedOverworldDraft);
    return true;
}

const OverworldLayout& MakerSession::overworldLayout() const
{
    static const OverworldLayout empty;
    return overworld_ ? overworld_->layout : empty;
}

OverworldSlot MakerSession::currentScreenSlot() const
{
    const auto& screens = overworldLayout().screens;
    const auto found =
        std::ranges::find(screens, currentScreen_, &OverworldScreenSpec::id);
    return found != screens.end() ? found->slot : OverworldSlot {};
}

const Puzzle::Definition* MakerSession::overworldDefinition(
    OverworldScreenId screen) const
{
    if (!overworld_) return nullptr;
    const auto found = std::ranges::find(
        overworld_->components, screen, &OverworldComponent::screen);
    return found != overworld_->components.end() ? found->definition.get()
                                                 : nullptr;
}

void MakerSession::restoreCurrentOverworldScreen()
{
    if (!overworldDefinition(currentScreen_)) {
        currentScreen_ = overworld_->layout.screens.front().id;
        clearSelection();
        clearTileInspection();
    }
    const bool assigning = editor_.groundAssignmentPainting();
    const bool showColors = editor_.showGroundAssignmentColors();
    editor_.loadOverworldDraft(
        *overworldDefinition(currentScreen_), currentScreen_);
    if (assigning) editor_.setGroundAssignmentPainting(true);
    editor_.showGroundAssignmentColors() = showColors;
    clearLinkSelection();
}

bool MakerSession::selectOverworldScreen(OverworldScreenId screen)
{
    if (!overworldDefinition(screen)) return false;
    if (screen != currentScreen_) {
        endStroke();
        clearSelection();
        clearTileInspection();
        const OverworldSlot previous = currentScreenSlot();
        const auto endpoint = selectedLinkEndpoint();
        currentScreen_ = screen;
        restoreCurrentOverworldScreen();
        ++editRevision_;
        if (endpoint &&
            endpoint->kind == PuzzleEditor::LinkEndpointKind::Portal) {
            const OverworldSlot current = currentScreenSlot();
            selectedLinkEndpoint_ = *endpoint;
            selectedLinkEndpoint_->cell.x += (previous.x - current.x) *
                static_cast<int>(overworldLayout().screenWidth);
            selectedLinkEndpoint_->cell.y += (previous.y - current.y) *
                static_cast<int>(overworldLayout().screenHeight);
        }
    }
    status_ = trf(MakerText::SelectedOverworldScreen, { { "screen", screen } });
    return true;
}

bool MakerSession::moveOverworldScreen(
    OverworldScreenId screen,
    OverworldSlot destination)
{
    endStroke();
    if (!overworld_) return false;
    const auto& screens = overworld_->layout.screens;
    const auto source =
        std::ranges::find(screens, screen, &OverworldScreenSpec::id);
    if (source == screens.end()) {
        status_ = tr(MakerText::ThatOverworldScreenNoLongerExists);
        return false;
    }
    if (std::ranges::find(screens, destination, &OverworldScreenSpec::slot) !=
        screens.end()) {
        status_ = tr(MakerText::ChooseAnEmptyOverworldSlot);
        return false;
    }

    auto draft = activeOverworldDraft();
    draft.layout->screens[static_cast<std::size_t>(source - screens.begin())]
        .slot = destination;
    if (!validateOverworldEdit(draft)) return false;

    cancelMove();
    auto before = *overworld_;
    overworld_->layout = std::move(*draft.layout);
    clearLinkSelection();
    recordOverworldChange(std::move(before));
    status_ = trf(MakerText::MovedOverworldScreen, { { "screen", screen } });
    return true;
}

bool MakerSession::deleteOverworldScreen(OverworldScreenId screen)
{
    endStroke();
    const auto* definition = overworldDefinition(screen);
    if (!definition) {
        status_ = tr(MakerText::ThatOverworldScreenNoLongerExists);
        return false;
    }
    if (overworld_->layout.screens.size() == 1) {
        status_ = tr(MakerText::TheOverworldNeedsAtLeastOne);
        return false;
    }

    const bool removedStart = hasOverworldPlayer(*definition);
    auto draft = activeOverworldDraft();
    std::erase_if(draft.layout->screens, [screen](const auto& spec) {
        return spec.id == screen;
    });
    std::erase_if(draft.definitions, [screen](const auto& component) {
        return component.screen == screen;
    });

    std::map<uint32_t, std::size_t> survivingPortalCounts;
    for (const auto& portal : definition->portals) {
        if (portal.overworldPair != 0)
            survivingPortalCounts.try_emplace(portal.overworldPair, 0);
    }
    std::set<uint32_t> portalColors;
    for (const auto& component : draft.definitions) {
        for (const auto& portal : component.definition.portals) {
            portalColors.insert(portalColorKey(portal.color));
            if (const auto count =
                    survivingPortalCounts.find(portal.overworldPair);
                count != survivingPortalCounts.end()) {
                ++count->second;
            }
        }
    }
    for (auto& component : draft.definitions) {
        for (auto& selector : component.definition.selectors) {
            std::erase_if(
                selector.prerequisites, [screen](Puzzle::SelectorRef source) {
                    return source.screen == screen;
                });
        }
        auto& portals = component.definition.portals;
        for (auto& portal : portals) {
            const auto count = survivingPortalCounts.find(portal.overworldPair);
            if (count == survivingPortalCounts.end() || count->second != 1)
                continue;
            // An orphan becomes an ordinary, unpaired portal. Its color must
            // not accidentally connect it to an existing local pair.
            if (std::ranges::any_of(portals, [&](const Puzzle::Portal& other) {
                    return other.overworldPair == 0 &&
                        PuzzleEditor::sameLinkColor(other.color, portal.color);
                })) {
                portal.color = nextUnusedPortalColor(portalColors);
                portalColors.insert(portalColorKey(portal.color));
            }
            portal.overworldPair = 0;
        }
    }
    if (!validateOverworldEdit(draft)) return false;

    auto edited = *overworld_;
    edited.layout = std::move(*draft.layout);
    const auto removed = std::ranges::find(
        edited.components, screen, &OverworldComponent::screen);
    edited.editArchive().push_back(*removed);
    edited.components.erase(removed);
    bool refreshCurrent = screen == currentScreen_;
    // The draft and the live components use the same order. Keep sharing the
    // unchanged component definitions with the undo entry.
    for (std::size_t index = 0; index < edited.components.size(); ++index) {
        auto& component = edited.components[index];
        auto& replacement = draft.definitions[index].definition;
        if (*component.definition == replacement) continue;
        component.definition =
            std::make_shared<const Puzzle::Definition>(std::move(replacement));
        refreshCurrent |= component.screen == currentScreen_;
    }

    cancelMove();
    if (screen == currentScreen_) {
        const auto origin = currentScreenSlot();
        const auto nearest = std::ranges::min_element(
            edited.layout.screens, {}, [&](const OverworldScreenSpec& spec) {
                const auto distance =
                    std::abs(static_cast<int64_t>(spec.slot.x) - origin.x) +
                    std::abs(static_cast<int64_t>(spec.slot.y) - origin.y);
                return std::pair { distance, spec.id };
            });
        currentScreen_ = nearest->id;
        clearSelection();
        clearTileInspection();
    }
    auto before = std::exchange(*overworld_, std::move(edited));
    if (refreshCurrent) restoreCurrentOverworldScreen();
    clearLinkSelection();
    if (selectedPuzzleSelectorSource_ &&
        selectedPuzzleSelectorSource_->screen == screen)
        clearPuzzleSelectorSource();
    recordOverworldChange(std::move(before));
    status_ = trf(MakerText::ArchivedOverworldScreen, { { "screen", screen } });
    if (removedStart) {
        status_ += ' ';
        status_ += tr(MakerText::PlaceANewLorekeeperStartBefore);
    }
    return true;
}

std::vector<OverworldScreenId> MakerSession::archivedOverworldScreens() const
{
    if (!overworld_) return {};
    std::set<OverworldScreenId> ids(
        repositoryArchivedScreenIds_.begin(),
        repositoryArchivedScreenIds_.end());
    for (const auto& component : *overworld_->archivedScreens)
        ids.insert(component.screen);
    for (const auto& component : overworld_->components)
        ids.erase(component.screen);
    return { ids.begin(), ids.end() };
}

void MakerSession::setRepositoryArchivedScreenIds(
    std::vector<OverworldScreenId> ids)
{
    repositoryArchivedScreenIds_ = std::move(ids);
    std::erase(repositoryArchivedScreenIds_, 0U);
    std::ranges::sort(repositoryArchivedScreenIds_);
    repositoryArchivedScreenIds_.erase(
        std::ranges::unique(repositoryArchivedScreenIds_).begin(),
        repositoryArchivedScreenIds_.end());
}

bool MakerSession::hasLocalArchivedScreen(OverworldScreenId screen) const
{
    return overworld_ &&
        std::ranges::find(
            *overworld_->archivedScreens,
            screen,
            &OverworldComponent::screen) != overworld_->archivedScreens->end();
}

bool MakerSession::restoreOverworldScreen(
    OverworldScreenId screen,
    OverworldSlot destination)
{
    if (!overworld_) return false;
    const auto& archive = *overworld_->archivedScreens;
    const auto found =
        std::ranges::find(archive, screen, &OverworldComponent::screen);
    if (found == archive.end()) {
        status_ = tr(MakerText::ThatOverworldScreenIsNoLonger);
        return false;
    }
    return restoreArchivedScreen(
        found->draftOverride(),
        destination,
        static_cast<std::size_t>(found - archive.begin()));
}

bool MakerSession::restoreOverworldScreen(
    OverworldDefinitionOverride source,
    OverworldSlot destination)
{
    if (!overworld_) return false;
    if (hasLocalArchivedScreen(source.screen))
        return restoreOverworldScreen(source.screen, destination);
    return restoreArchivedScreen(std::move(source), destination, std::nullopt);
}

bool MakerSession::restoreArchivedScreen(
    OverworldDefinitionOverride restored,
    OverworldSlot destination,
    std::optional<std::size_t> localIndex)
{
    endStroke();
    const auto screen = restored.screen;
    if (!screen || overworldDefinition(screen)) {
        status_ = tr(MakerText::ThatOverworldScreenIDIsUnavailable);
        return false;
    }
    const auto& screens = overworld_->layout.screens;
    if (std::ranges::find(screens, destination, &OverworldScreenSpec::slot) !=
        screens.end()) {
        status_ = tr(MakerText::ChooseAnEmptyOverworldSlot);
        return false;
    }
    OverworldScreenSpec spec {
        .id = screen,
        .file = "screen" + std::to_string(screen) + ".scr",
        .slot = destination,
    };
    auto draft = activeOverworldDraft();
    const auto adjustments = reconcileRestoredScreen(draft, restored);
    draft.layout->screens.push_back(spec);
    draft.definitions.push_back(std::move(restored));
    if (!validateOverworldEdit(draft)) return false;

    cancelMove();
    auto before = *overworld_;
    auto& restoredDraft = draft.definitions.back();
    if (localIndex &&
        *before.archivedScreens->at(*localIndex).definition ==
            restoredDraft.definition)
        overworld_->components.push_back(
            before.archivedScreens->at(*localIndex));
    else
        overworld_->components.push_back(
            OverworldComponent::fromDraft(std::move(restoredDraft)));
    if (localIndex) {
        auto& archive = overworld_->editArchive();
        archive.erase(
            archive.begin() + static_cast<std::ptrdiff_t>(*localIndex));
    }
    overworld_->layout.screens.push_back(std::move(spec));
    currentScreen_ = screen;
    clearSelection();
    clearTileInspection();
    clearPuzzleSelectorSource();
    restoreCurrentOverworldScreen();
    recordOverworldChange(std::move(before));
    status_ =
        trf(MakerText::RestoredOverworldScreen, { { "screen", screen } }) +
        adjustments;
    return true;
}

void MakerSession::toggleFullOverworld()
{
    endStroke();
    showFullOverworld_ = !showFullOverworld_;
}

void MakerSession::selectPuzzleSelectorBrush()
{
    if (!overworld()) return;
    placingTileDecoration_ = false;
    randomTileVariation_ = false;
    setTool(Tool::Paint);
    cancelMove();
    placingSelector_ = true;
}

std::optional<MakerSession::OverworldCell> MakerSession::overworldCell(
    GridPosition3 cell,
    bool visibleOnly) const
{
    if (!overworld_ || cell.z < 0) return std::nullopt;
    const auto& layout = overworld_->layout;
    const int width = static_cast<int>(layout.screenWidth);
    const int height = static_cast<int>(layout.screenHeight);
    const auto origin = currentScreenSlot();
    const auto relativeX = floorDivide(cell.x, width);
    const auto relativeY = floorDivide(cell.y, height);
    if (visibleOnly && !showFullOverworld_ && (relativeX != 0 || relativeY != 0))
        return std::nullopt;
    const auto x = static_cast<int64_t>(origin.x) + relativeX;
    const auto y = static_cast<int64_t>(origin.y) + relativeY;
    if (!std::in_range<int>(x) || !std::in_range<int>(y)) return std::nullopt;
    const OverworldSlot slot { static_cast<int>(x), static_cast<int>(y) };
    const auto found =
        std::ranges::find(layout.screens, slot, &OverworldScreenSpec::slot);
    // The picking plane is unbounded. Grow only into slots touching an
    // existing screen, including diagonals, wherever it is on the map.
    if (visibleOnly && found == layout.screens.end() &&
        std::ranges::none_of(layout.screens, [&](const auto& screen) {
            return std::abs(x - screen.slot.x) <= 1 &&
                std::abs(y - screen.slot.y) <= 1;
        }))
        return std::nullopt;
    return OverworldCell {
        .slot = slot,
        .local = { positiveRemainder(cell.x, width),
                   positiveRemainder(cell.y, height),
                   cell.z },
        .screen = found != layout.screens.end() ? found->id : 0,
    };
}

const Puzzle::PuzzleSelector* MakerSession::puzzleSelectorAt(
    GridPosition3 cell, bool visibleOnly) const
{
    const auto address = overworldCell(cell, visibleOnly);
    const auto* definition =
        address ? overworldDefinition(address->screen) : nullptr;
    if (!definition) return nullptr;
    const auto found = std::ranges::find(
        definition->selectors, address->local, &Puzzle::PuzzleSelector::cell);
    return found != definition->selectors.end() ? &*found : nullptr;
}

const Puzzle::PuzzleSelector* MakerSession::puzzleSelector(
    Puzzle::SelectorRef reference) const
{
    const auto* definition = overworldDefinition(reference.screen);
    if (!definition) return nullptr;
    const auto found = std::ranges::find(
        definition->selectors, reference.id, &Puzzle::PuzzleSelector::id);
    return found != definition->selectors.end() ? &*found : nullptr;
}

std::optional<GridPosition3> MakerSession::puzzleSelectorCell(
    Puzzle::SelectorRef reference,
    bool visibleOnly) const
{
    if (visibleOnly && !showFullOverworld_ && reference.screen != currentScreen_)
        return std::nullopt;
    const auto* selector = puzzleSelector(reference);
    if (!selector) return std::nullopt;
    const auto& layout = overworldLayout();
    const auto screen = std::ranges::find(
        layout.screens, reference.screen, &OverworldScreenSpec::id);
    const OverworldSlot origin = currentScreenSlot();
    const int x = screen->slot.x - origin.x;
    const int y = screen->slot.y - origin.y;
    return GridPosition3 {
        selector->cell.x + x * static_cast<int>(layout.screenWidth),
        selector->cell.y + y * static_cast<int>(layout.screenHeight),
        selector->cell.z,
    };
}

std::optional<GridPosition3> MakerSession::selectedPuzzleSelectorSource() const
{
    return selectedPuzzleSelectorSource_
        ? puzzleSelectorCell(*selectedPuzzleSelectorSource_, false)
        : std::nullopt;
}

void MakerSession::clearPuzzleSelectorSource()
{
    selectedPuzzleSelectorSource_.reset();
}

std::vector<MakerSession::SelectorConnection> MakerSession::
    puzzleSelectorConnections(bool visibleOnly) const
{
    std::vector<SelectorConnection> connections;
    collectPuzzleSelectorConnections(visibleOnly, connections);
    return connections;
}

void MakerSession::appendPuzzleSelectorConnections(
    bool visibleOnly, ArenaVector<SelectorConnection>& connections) const
{
    collectPuzzleSelectorConnections(visibleOnly, connections);
}

template <class Connections>
void MakerSession::collectPuzzleSelectorConnections(
    bool visibleOnly, Connections& connections) const
{
    if (!overworld_) return;
    for (const auto& component : overworld_->components) {
        for (const auto& selector : component.definition->selectors) {
            if (selector.prerequisites.empty()) continue;
            const auto destination =
                puzzleSelectorCell({ component.screen, selector.id }, visibleOnly);
            if (!destination) continue;
            for (const auto& prerequisite : selector.prerequisites) {
                if (const auto source = puzzleSelectorCell(prerequisite, visibleOnly)) {
                    connections.push_back(
                        { .source = *source, .destination = *destination });
                }
            }
        }
    }
}

bool MakerSession::dependsOnSelector(
    Puzzle::SelectorRef selector,
    Puzzle::SelectorRef prerequisite) const
{
    std::set<std::pair<uint32_t, uint32_t>> visited;
    std::vector pending { selector };
    while (!pending.empty()) {
        const auto candidate = pending.back();
        pending.pop_back();
        if (candidate == prerequisite) return true;
        if (!visited.emplace(candidate.screen, candidate.id).second) continue;
        if (const auto* entry = puzzleSelector(candidate)) {
            pending.insert(
                pending.end(),
                entry->prerequisites.begin(),
                entry->prerequisites.end());
        }
    }
    return false;
}

bool MakerSession::clickPuzzleSelectorConnection(GridPosition3 cell)
{
    if (tool_ != Tool::ConnectSelectors) return false;
    endStroke();
    const auto* selector = puzzleSelectorAt(cell);
    if (!selector) {
        clearPuzzleSelectorSource();
        status_ = tr(MakerText::ChooseAPuzzleSelectorToComplete);
        return false;
    }
    const auto address = *overworldCell(cell);
    const Puzzle::SelectorRef clicked { address.screen, selector->id };
    if (!selectedPuzzleSelectorSource_) {
        selectedPuzzleSelectorSource_ = clicked;
        status_ = tr(MakerText::ChooseThePuzzleSelectorToUnlock);
        return true;
    }
    const auto source = *selectedPuzzleSelectorSource_;
    if (source == clicked) {
        status_ = tr(MakerText::ChooseADifferentPuzzleSelectorTo);
        return false;
    }

    auto definition = *overworldDefinition(clicked.screen);
    auto& prerequisites =
        std::ranges::find(
            definition.selectors, clicked.id, &Puzzle::PuzzleSelector::id)
            ->prerequisites;
    const bool removed = std::erase(prerequisites, source) != 0;
    if (!removed) {
        if (dependsOnSelector(source, clicked)) {
            status_ = tr(MakerText::ThatConnectionWouldCreateACycle);
            return false;
        }
        prerequisites.push_back(source);
    }
    auto before = *overworld_;
    (void)updateOverworldDefinition(clicked.screen, std::move(definition));
    if (clicked.screen == currentScreen_) restoreCurrentOverworldScreen();
    recordOverworldChange(std::move(before));
    status_ = removed ? tr(MakerText::RemovedPuzzleSelectorConnection)
                      : tr(MakerText::ConnectedPuzzleSelectors);
    return true;
}

void MakerSession::pruneSelectorConnections(
    const std::set<std::pair<OverworldScreenId, uint32_t>>& deleted)
{
    if (deleted.empty()) return;
    const auto isDeleted = [&](Puzzle::SelectorRef reference) {
        return deleted.contains({ reference.screen, reference.id });
    };
    if (selectedPuzzleSelectorSource_ &&
        isDeleted(*selectedPuzzleSelectorSource_))
        clearPuzzleSelectorSource();
    bool refreshCurrent = false;
    for (auto& component : overworld_->components) {
        const auto referencesDeleted =
            [&](const Puzzle::PuzzleSelector& selector) {
                return std::ranges::any_of(selector.prerequisites, isDeleted);
            };
        if (!std::ranges::any_of(
                component.definition->selectors, referencesDeleted))
            continue;
        auto definition = *component.definition;
        for (auto& selector : definition.selectors)
            std::erase_if(selector.prerequisites, isDeleted);
        component.definition =
            std::make_shared<const Puzzle::Definition>(std::move(definition));
        refreshCurrent |= component.screen == currentScreen_;
    }
    if (refreshCurrent) restoreCurrentOverworldScreen();
}

void MakerSession::removeOverworldPlayerFromOtherScreens(
    OverworldScreenId screen)
{
    bool refreshCurrent = false;
    for (auto& component : overworld_->components) {
        if (component.screen == screen ||
            !hasOverworldPlayer(*component.definition))
            continue;
        auto definition = *component.definition;
        if (PuzzleEditor::removeOverworldPlayer(definition)) {
            component.definition = std::make_shared<const Puzzle::Definition>(
                std::move(definition));
            refreshCurrent |= component.screen == currentScreen_;
        }
    }
    if (refreshCurrent) restoreCurrentOverworldScreen();
}

const Puzzle::Portal* MakerSession::overworldPortalAt(GridPosition3 cell) const
{
    const auto address = overworldCell(cell, false);
    const auto* definition =
        address ? overworldDefinition(address->screen) : nullptr;
    if (!definition) return nullptr;
    const auto found = std::ranges::find(
        definition->portals, address->local, &Puzzle::Portal::cell);
    return found != definition->portals.end() ? &*found : nullptr;
}

bool MakerSession::hasOverworldPortal(GridPosition3 cell) const
{
    const auto address = overworldCell(cell, false);
    const auto* definition =
        address ? overworldDefinition(address->screen) : nullptr;
    if (!definition ||
        std::cmp_greater_equal(address->local.z, definition->layers.size()))
        return false;
    const auto [x, y, z] = address->local;
    const auto tile =
        charToTileType(definition->layers[z][y][x]).value_or(TileType::Air);
    if (tileTypeIsPortal(tile)) return true;
    const auto plate = std::ranges::find(
        definition->plates, address->local, &Puzzle::Plate::cell);
    return plate != definition->plates.end() && tileTypeIsPortal(plate->tile);
}

std::vector<GridPosition3> MakerSession::overworldPortalPeers(
    GridPosition3 cell) const
{
    std::vector<GridPosition3> peers;
    collectOverworldPortalPeers(cell, peers);
    return peers;
}

void MakerSession::appendOverworldPortalPeers(
    GridPosition3 cell, ArenaVector<GridPosition3>& peers) const
{
    collectOverworldPortalPeers(cell, peers);
}

template <class Cells>
void MakerSession::collectOverworldPortalPeers(GridPosition3 cell, Cells& peers) const
{
    const auto address = overworldCell(cell, false);
    const auto* portal = overworldPortalAt(cell);
    if (!portal) return;
    const auto& layout = overworldLayout();
    const OverworldSlot origin = currentScreenSlot();
    for (const auto& screen : layout.screens) {
        if (portal->overworldPair == 0 && screen.id != address->screen)
            continue;
        const int offsetX =
            (screen.slot.x - origin.x) * static_cast<int>(layout.screenWidth);
        const int offsetY =
            (screen.slot.y - origin.y) * static_cast<int>(layout.screenHeight);
        for (const auto& candidate : overworldDefinition(screen.id)->portals) {
            if (candidate.overworldPair != portal->overworldPair) continue;
            if (portal->overworldPair == 0 &&
                (candidate.scope != portal->scope ||
                 !PuzzleEditor::sameLinkColor(candidate.color, portal->color)))
                continue;
            const GridPosition3 position { candidate.cell.x + offsetX,
                                           candidate.cell.y + offsetY,
                                           candidate.cell.z };
            if (position != cell) peers.push_back(position);
        }
    }
}

Vec3 MakerSession::unusedOverworldPortalColor(
    std::optional<Vec3> reserved) const
{
    std::set<uint32_t> used;
    if (reserved) used.insert(portalColorKey(*reserved));
    for (const auto& component : overworld_->components) {
        for (const auto& portal : component.definition->portals)
            used.insert(portalColorKey(portal.color));
    }
    return nextUnusedPortalColor(used);
}

bool MakerSession::connectOverworldPortals(
    GridPosition3 first,
    GridPosition3 second)
{
    if (!overworldPortalPeers(first).empty() ||
        !overworldPortalPeers(second).empty()) {
        status_ = tr(MakerText::DisconnectAnAssignedPortalBeforeMaking);
        return false;
    }
    const auto firstAddress = overworldCell(first, false);
    const auto secondAddress = overworldCell(second, false);
    if (!firstAddress || !secondAddress) return false;
    uint32_t pair = 0;
    if (firstAddress->screen != secondAddress->screen) {
        std::set<uint32_t> used;
        const auto reservePairs =
            [&](const std::vector<OverworldComponent>& components) {
                for (const auto& component : components)
                    for (const auto& portal : component.definition->portals)
                        used.insert(portal.overworldPair);
            };
        reservePairs(overworld_->components);
        reservePairs(*overworld_->archivedScreens);
        pair = 1;
        while (used.contains(pair))
            ++pair;
    }
    const Vec3 color = unusedOverworldPortalColor();
    const std::array updates {
        Puzzle::Portal { .cell = first, .color = color, .overworldPair = pair },
        Puzzle::Portal { .cell = second, .color = color, .overworldPair = pair },
    };
    return updateOverworldPortals(
        updates, std::string(tr(MakerText::PairedPortals)));
}

bool MakerSession::disconnectOverworldPortal(GridPosition3 cell)
{
    const auto peers = overworldPortalPeers(cell);
    if (peers.empty()) return false;
    const Vec3 color = unusedOverworldPortalColor();
    std::vector<Puzzle::Portal> updates { { .cell = cell, .color = color } };
    if (overworldPortalAt(cell)->overworldPair != 0 && peers.size() == 1) {
        updates.push_back({ .cell = peers.front(),
                            .color = unusedOverworldPortalColor(color) });
    }
    return updateOverworldPortals(
        updates, std::string(tr(MakerText::UnpairedPortal)));
}

bool MakerSession::recolorOverworldPortals(GridPosition3 cell, Vec3 color)
{
    const auto valid = [](float value) {
        return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
    };
    if (!valid(color.x) || !valid(color.y) || !valid(color.z)) return false;
    const auto* portal = overworldPortalAt(cell);
    if (!portal || PuzzleEditor::sameLinkColor(portal->color, color))
        return false;
    auto members = overworldPortalPeers(cell);
    members.push_back(cell);
    std::vector<Puzzle::Portal> updates;
    for (const auto member : members) {
        const auto address = *overworldCell(member, false);
        const auto& portals = overworldDefinition(address.screen)->portals;
        for (const auto& existing : portals) {
            if (existing.scope != portal->scope ||
                !PuzzleEditor::sameLinkColor(existing.color, color))
                continue;
            const GridPosition3 relative {
                existing.cell.x + member.x - address.local.x,
                existing.cell.y + member.y - address.local.y,
                existing.cell.z,
            };
            if (std::ranges::find(members, relative) == members.end()) {
                status_ = tr(MakerText::ThatColorIsAlreadyUsedBy);
                return false;
            }
        }
        Puzzle::Portal updated = *overworldPortalAt(member);
        updated.cell = member;
        updated.color = color;
        updates.push_back(updated);
    }
    return updateOverworldPortals(
        updates, std::string(tr(MakerText::UpdatedPortalColor)));
}

bool MakerSession::updateOverworldPortals(
    std::span<const Puzzle::Portal> updates,
    std::string status)
{
    endStroke();
    auto edited = *overworld_;
    bool refreshCurrent = false;
    for (Puzzle::Portal portal : updates) {
        const auto address = overworldCell(portal.cell, false);
        if (!address || address->screen == 0) return false;
        const auto component = std::ranges::find(
            edited.components, address->screen, &OverworldComponent::screen);
        auto definition =
            std::make_shared<Puzzle::Definition>(*component->definition);
        portal.cell = address->local;
        const auto found = std::ranges::find(
            definition->portals, portal.cell, &Puzzle::Portal::cell);
        if (found != definition->portals.end()) {
            *found = portal;
        } else {
            definition->portals.push_back(portal);
            std::ranges::sort(
                definition->portals, {}, [](const Puzzle::Portal& record) {
                    return std::array { record.cell.z,
                                        record.cell.y,
                                        record.cell.x };
                });
        }
        component->definition = std::move(definition);
        refreshCurrent |= address->screen == currentScreen_;
    }
    auto before = std::exchange(*overworld_, std::move(edited));
    if (refreshCurrent) {
        const auto selection = selectedLinkEndpoint_;
        restoreCurrentOverworldScreen();
        selectedLinkEndpoint_ = selection;
    }
    recordOverworldChange(std::move(before));
    status_ = std::move(status);
    return true;
}

bool MakerSession::updateOverworldDefinition(
    OverworldScreenId screen,
    Puzzle::Definition definition)
{
    auto& components = overworld_->components;
    const auto found =
        std::ranges::find(components, screen, &OverworldComponent::screen);
    if (found == components.end() || *found->definition == definition)
        return false;
    found->definition =
        std::make_shared<const Puzzle::Definition>(std::move(definition));
    return true;
}

void MakerSession::recordOverworldChange(OverworldState before)
{
    constexpr auto limits = PuzzleEditor::HistoryLimits {};
    overworld_->maskHistoryBytes = changedMaskBytes(before, *overworld_);
    overworld_->revision = ++nextOverworldRevision_;
    overworldUndo_.push_back(std::move(before));
    if (overworldUndo_.size() > limits.maxRecords)
        overworldUndo_.erase(overworldUndo_.begin());
    // Keep at least the most recent whole stroke, including a large brush
    // across multiple screens. Evict only complete older undo transactions.
    if (overworld_->maskHistoryBytes) {
        auto bytes = overworld_->maskHistoryBytes;
        for (std::size_t i = overworldUndo_.size() - 1; i > 0; --i) {
            bytes += overworldUndo_[i].maskHistoryBytes;
            if (bytes > limits.maxBytes) {
                overworldUndo_.erase(overworldUndo_.begin(), overworldUndo_.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
    }
    overworldRedo_.clear();
    unsavedChanges_ = true;
    ++editRevision_;
}

OverworldDefinitionOverride MakerSession::OverworldComponent::draftOverride()
    const
{
    return { screen, *definition, sourceFingerprint };
}

MakerSession::OverworldComponent MakerSession::OverworldComponent::fromDraft(
    OverworldDefinitionOverride draft)
{
    return { draft.screen,
             std::make_shared<const Puzzle::Definition>(
                 std::move(draft.definition)),
             std::move(draft.sourceFingerprint) };
}

std::vector<MakerSession::OverworldComponent>& MakerSession::OverworldState::
    editArchive()
{
    if (archivedScreens.use_count() != 1)
        archivedScreens =
            std::make_shared<std::vector<OverworldComponent>>(*archivedScreens);
    return *archivedScreens;
}

OverworldDraftOverride MakerSession::activeOverworldDraft() const
{
    if (!overworld_) return {};
    OverworldDraftOverride result { .layout = overworld_->layout };
    result.definitions.reserve(overworld_->components.size());
    for (const auto& component : overworld_->components)
        result.definitions.push_back(component.draftOverride());
    return result;
}

OverworldDraftOverride MakerSession::overworldDraft() const
{
    auto result = activeOverworldDraft();
    if (!overworld_) return result;
    result.archivedScreens.reserve(overworld_->archivedScreens->size());
    for (const auto& component : *overworld_->archivedScreens)
        result.archivedScreens.push_back(component.draftOverride());
    return result;
}

bool MakerSession::validateOverworldEdit(const OverworldDraftOverride& draft)
{
    try {
        OverworldMap::validateDraft(draft);
        return true;
    } catch (const std::runtime_error& error) {
        status_ = error.what();
        return false;
    }
}

bool MakerSession::editOverworldLayers(
    LayerEdit edit,
    uint32_t layer,
    std::optional<uint32_t> water)
{
    auto draft = activeOverworldDraft();
    const auto& layout = *draft.layout;
    const std::vector<std::string> emptyLayer(
        layout.screenHeight,
        std::string(layout.screenWidth, tileTypeToChar(TileType::Air)));
    std::set<std::pair<OverworldScreenId, uint32_t>> deletedSelectors;
    PuzzleEditor componentEditor;
    componentEditor.enableExplicitLinkEditing();
    componentEditor.setHistoryLimits({ .maxRecords = 0 });

    for (auto& component : draft.definitions) {
        auto& definition = component.definition;
        const auto depth = definition.layers.size();
        if ((edit == LayerEdit::Insert && layer <= depth) ||
            (edit == LayerEdit::Erase && layer < depth)) {
            if (edit == LayerEdit::Erase) {
                for (const auto& selector : definition.selectors) {
                    if (std::cmp_equal(selector.cell.z, layer))
                        deletedSelectors.emplace(component.screen, selector.id);
                }
                // A component needs an authored layer even when its only one is
                // removed.
                if (depth == 1) definition.layers.push_back(emptyLayer);
            }
            componentEditor.loadOverworldDraft(
                std::move(definition), component.screen);
            if (edit == LayerEdit::Insert && layer == depth) {
                componentEditor.setActiveLayer(static_cast<int>(layer) - 1);
                componentEditor.addLayerAbove();
            } else {
                componentEditor.setActiveLayer(static_cast<int>(layer));
                if (edit == LayerEdit::Insert)
                    componentEditor.addLayerBelow();
                else
                    componentEditor.deleteActiveLayer();
            }
            definition = componentEditor.documentDefinition();
        }
        definition.waterLayer = water;
        if (water && *water >= definition.layers.size()) {
            definition.layers.resize(
                static_cast<std::size_t>(*water) + 1, emptyLayer);
        }
    }

    const auto deleted = [&](Puzzle::SelectorRef selector) {
        return deletedSelectors.contains({ selector.screen, selector.id });
    };
    if (!deletedSelectors.empty()) {
        for (auto& component : draft.definitions) {
            for (auto& selector : component.definition.selectors)
                std::erase_if(selector.prerequisites, deleted);
        }
    }
    if (!validateOverworldEdit(draft)) return false;

    auto before = *overworld_;
    for (auto& component : draft.definitions) {
        (void)updateOverworldDefinition(
            component.screen, std::move(component.definition));
    }
    if (selectedPuzzleSelectorSource_ && deleted(*selectedPuzzleSelectorSource_))
        clearPuzzleSelectorSource();
    restoreCurrentOverworldScreen();
    editor_.setActiveLayer(static_cast<int>(layer));
    recordOverworldChange(std::move(before));
    return true;
}

void MakerSession::replaceOverworld(
    OverworldDraftOverride draft,
    std::string name)
{
    OverworldMap::validateDraft(draft);
    OverworldState state { .layout = std::move(*draft.layout) };
    state.components.reserve(draft.definitions.size());
    OverworldScreenId preferredScreen = state.layout.screens.front().id;
    for (auto& component : draft.definitions) {
        if (hasOverworldPlayer(component.definition))
            preferredScreen = component.screen;
        component.definition.character = CharacterType::Lorekeeper;
        state.components.push_back(
            OverworldComponent::fromDraft(std::move(component)));
    }
    auto& archive = state.editArchive();
    archive.reserve(draft.archivedScreens.size());
    for (auto& component : draft.archivedScreens)
        archive.push_back(OverworldComponent::fromDraft(std::move(component)));
    endStroke();
    clearSelection();
    clearTileInspection();
    overworld_ = std::move(state);
    repositoryArchivedScreenIds_.clear();
    overworldUndo_.clear();
    overworldRedo_.clear();
    savedOverworldRevision_ = nextOverworldRevision_ = 0;
    currentScreen_ = preferredScreen;
    editor_.setHistoryLimits({ .maxRecords = 0 });
    restoreCurrentOverworldScreen();
    placingTileDecoration_ = false;
    setTool(Tool::Paint);
    placingSelector_ = false;
    editor_.setSelectedTile(TileType::Wall);
    randomTileVariation_ = false;
    draftName_ = std::move(name);
    draftId_.reset();
    unsavedChanges_ = false;
    needsSave_ = false;
    ++editRevision_;
    linkLayerIsolated_ = false;
}

bool MakerSession::attachSelectorPuzzle(
    GridPosition3 cell,
    std::optional<std::string> draftName,
    std::optional<std::string> draftId)
{
    endStroke();
    if ((draftName && draftName->empty()) || (draftId && draftId->empty())) {
        status_ = tr(MakerText::ChooseASavedMakerPuzzle);
        return false;
    }
    const auto address = overworldCell(cell);
    const auto* original =
        address ? overworldDefinition(address->screen) : nullptr;
    if (!original) return false;
    auto definition = *original;
    const auto selector = std::ranges::find(
        definition.selectors, address->local, &Puzzle::PuzzleSelector::cell);
    if (selector == definition.selectors.end()) return false;
    if (selector->draftName == draftName && selector->draftId == draftId &&
        !selector->target)
        return true;
    const bool attached = draftName || draftId;
    auto before = *overworld_;
    selector->target.reset();
    selector->draftName = draftName;
    selector->draftId = std::move(draftId);
    (void)updateOverworldDefinition(address->screen, std::move(definition));
    if (address->screen == currentScreen_) restoreCurrentOverworldScreen();
    recordOverworldChange(std::move(before));
    status_ = draftName
        ? trf(MakerText::AttachedName, { { "name", *draftName } })
        : std::string(
              tr(attached ? MakerText::AttachedSavedPuzzle
                          : MakerText::RemovedPuzzleAttachment));
    return true;
}

const Puzzle::Lectern* MakerSession::lecternAt(GridPosition3 cell) const
{
    const auto* records = &editor_.lecterns();
    if (overworld()) {
        const auto address = overworldCell(cell);
        const auto* definition = address ? overworldDefinition(address->screen) : nullptr;
        if (!definition) return nullptr;
        records = &definition->lecterns;
        cell = address->local;
    }
    const auto index = recordIndex(*records, cell);
    return index ? &(*records)[*index] : nullptr;
}

bool MakerSession::editLectern(GridPosition3 cell, std::string text)
{
    endStroke();
    const auto address = overworldCell(cell);
    if (overworld() && (!address || address->screen == 0)) return false;
    const auto* neighbor = address && address->screen != currentScreen_
        ? overworldDefinition(address->screen) : nullptr;
    const auto& records = neighbor ? neighbor->lecterns : editor_.lecterns();
    const auto index = recordIndex(records, address ? address->local : cell);
    if (!index) return false;
    if (records[*index].text == text) return true;
    if (!neighbor)
        return finishEditorEdit(editor_.setLecternText(*index, std::move(text)));
    auto before = *overworld_;
    auto definition = *neighbor;
    definition.lecterns[*index].text = std::move(text);
    (void)updateOverworldDefinition(address->screen, std::move(definition));
    recordOverworldChange(std::move(before));
    status_ = tr(MakerText::UpdatedLecternText);
    return true;
}

std::size_t MakerSession::resizeTileLossCount(const BoardResize& board) const
{
    const char air = tileTypeToChar(TileType::Air);
    std::size_t count = 0;
    for (const auto& layer : editor_.documentLayers()) {
        for (int y = 0; y < static_cast<int>(layer.size()); ++y) {
            const std::string& row = layer[static_cast<std::size_t>(y)];
            for (int x = 0; x < static_cast<int>(row.size()); ++x) {
                if (row[static_cast<std::size_t>(x)] != air && !board.contains({ x, y, 0 })) ++count;
            }
        }
    }
    const auto cropped = [&](const auto& record) { return !board.contains(record.cell); };
    count += static_cast<std::size_t>(std::ranges::count_if(editor_.coveredPlates(), cropped));
    count += static_cast<std::size_t>(std::ranges::count_if(editor_.fences(), cropped));
    return count;
}

bool MakerSession::resizeDraft(
    const BoardResize& board, bool allowCrop, const GroundMaskLoader& loadMask)
{
    if (overworld()) {
        status_ = tr(MakerText::OverworldScreensShareOneSizePaint);
        return false;
    }
    const auto currentWidth = editor_.documentWidth();
    const auto currentHeight = editor_.documentHeight();
    const auto maxWidth = std::max(maxDraftDimension, currentWidth);
    const auto maxHeight = std::max(maxDraftDimension, currentHeight);
    if (std::cmp_less(board.size.x, minDraftDimension) || std::cmp_greater(board.size.x, maxWidth) ||
        std::cmp_less(board.size.y, minDraftDimension) || std::cmp_greater(board.size.y, maxHeight)) {
        status_ =
            trf(MakerText::BoardWidthHeightLimits,
                { { "minWidth", minDraftDimension },
                  { "maxWidth", maxWidth },
                  { "minHeight", minDraftDimension },
                  { "maxHeight", maxHeight } });
        return false;
    }
    if (board == BoardResize { .size = { static_cast<int>(currentWidth), static_cast<int>(currentHeight) } }) {
        return true;
    }
    if (!allowCrop && resizeTileLossCount(board) != 0) {
        status_ = tr(MakerText::ShrinkingToThisSizeWouldRemove);
        return false;
    }

    endStroke();
    cancelMove();
    if (!editor_.resizeDocument(board, true, loadMask)) {
        status_ = editor_.status();
        return false;
    }
    // What is selected stays on its cells.
    const auto follow = [&](GridPosition3& cell) {
        cell.x -= board.origin.x;
        cell.y -= board.origin.y;
    };
    if (selection_) {
        follow(selection_->min);
        follow(selection_->max);
    }
    if (inspectedCell_) follow(*inspectedCell_);
    if (selectedLinkEndpoint_) follow(selectedLinkEndpoint_->cell);
    if (!selection()) clearSelection();
    updateUnsavedChanges();
    status_ = tr(MakerText::ResizedBoard);
    return true;
}

MakerSession::SaveDraftResult MakerSession::saveDraft(
    const MakerDraftStore& store,
    std::string_view name,
    bool overwrite,
    const MoodLibrary* library)
{
    endStroke();
    try {
        std::string savedName(name);
        if (overworld()) {
            auto draft = overworldDraft();
            for (auto& component : draft.definitions)
                refreshBoardMood(component.definition.lighting, library);
            store.saveOverworld(savedName, draft, overwrite);
            // overworldDraft preserves component order. Keep the existing shared
            // definition for screens whose portable copy did not change.
            for (std::size_t index = 0; index < draft.definitions.size(); ++index) {
                auto& current = overworld_->components[index].definition;
                auto& saved = draft.definitions[index].definition;
                if (saved.lighting != current->lighting)
                    current = std::make_shared<const Puzzle::Definition>(std::move(saved));
            }
            savedOverworldRevision_ = overworld_->revision;
        } else {
            // Saving is when a puzzle's islands are placed.
            auto definition = editor_.bakedDocumentDefinition();
            refreshBoardMood(definition.lighting, library);
            auto saved = overwrite && draftId_ && savedName == draftName_
                ? store.saveById(*draftId_, definition)
                : store.save(savedName, definition, overwrite);
            savedName = std::move(saved.name);
            draftId_ = std::move(saved.id);
        }
        editor_.markDraftSaved(library);
        draftName_ = std::move(savedName);
        unsavedChanges_ = false;
        needsSave_ = false;
        ++editRevision_;
        status_ = tr(MakerText::SavedDraft);
        return SaveDraftResult::Saved;
    } catch (const MakerDraftStore::NameExists& error) {
        status_ = error.what();
        return SaveDraftResult::NameExists;
    } catch (const std::exception& error) {
        status_ = error.what();
        return SaveDraftResult::Failed;
    }
}

bool MakerSession::loadDraft(
    const MakerDraftStore& store,
    std::string_view name,
    std::optional<std::string_view> puzzleId)
{
    try {
        if (overworld()) {
            replaceOverworld(store.loadOverworld(name), std::string(name));
        } else {
            auto saved = puzzleId ? store.findPuzzleById(*puzzleId) : store.findPuzzleByName(name);
            if (!saved)
                throw std::runtime_error("This draft is no longer available.");
            auto definition = store.loadById(saved->id);
            replaceDraft(std::move(definition), std::move(saved->name));
            draftId_ = std::move(saved->id);
        }
        status_ = tr(MakerText::LoadedDraft);
        return true;
    } catch (const std::exception& error) {
        status_ = error.what();
        return false;
    }
}

void MakerSession::updateSavedDraftName(std::string_view id, std::string name)
{
    if (draftId_ && *draftId_ == id && draftName_ != name) {
        draftName_ = std::move(name);
        ++editRevision_;
    }
}

void MakerSession::updateSavedOverworldName(
    std::string_view previousName,
    std::string name)
{
    if (overworld() && draftName_ == previousName && draftName_ != name) {
        draftName_ = std::move(name);
        ++editRevision_;
    }
}

void MakerSession::detachDeletedDraft(
    std::string_view name,
    const std::optional<std::string>& id)
{
    const bool matches = id
        ? !overworld() && (draftId_ ? draftId_ == id : draftName_ == name)
        : overworld() && draftName_ == name;
    if (!matches || draftName_.empty()) return;
    endStroke();
    draftId_.reset();
    draftName_.clear();
    needsSave_ = true;
    ++editRevision_;
    status_ = tr(MakerText::SavedDraftDeletedThisBoardIs);
}

MakerRecoverySnapshot MakerSession::recoverySnapshot() const
{
    if (overworld())
        return { draftName_, std::nullopt, currentScreen_, overworldDraft() };
    return { draftName_, draftId_, std::nullopt, editor_.documentDefinition() };
}

bool MakerSession::restoreRecovery(MakerRecoverySnapshot snapshot)
{
    try {
        // A session restores only the kind of document it already edits. The
        // Maker keeps one session for puzzles and one for the overworld, and
        // gives each autosave to the matching one. This used to be checked in
        // one direction only: an overworld autosave handed to the puzzle
        // session turned it into a second overworld session and dropped the
        // puzzle it held.
        auto* world = std::get_if<OverworldDraftOverride>(&snapshot.document);
        if ((world != nullptr) != overworld()) {
            throw std::runtime_error(
                overworld()
                    ? std::string(tr(MakerText::OpenPuzzleMakerToRecoverThis))
                    : std::string(
                          tr(MakerText::OpenOverworldMakerToRecoverThis)));
        }
        if (world) {
            replaceOverworld(std::move(*world), std::move(snapshot.draftName));
            if (snapshot.activeScreen)
                (void)selectOverworldScreen(*snapshot.activeScreen);
        } else {
            auto& definition = std::get<Puzzle::Definition>(snapshot.document);
            const bool hasBoard = !definition.layers.empty() &&
                std::ranges::all_of(definition.layers, [](const auto& layer) {
                    return !layer.empty() &&
                        std::ranges::all_of(layer, [](const auto& row) {
                            return !row.empty();
                        });
                });
            if (!hasBoard)
                throw std::runtime_error("The autosave has no board.");
            replaceDraft(std::move(definition), std::move(snapshot.draftName));
            draftId_ = std::move(snapshot.draftId);
        }
        needsSave_ = true;
        status_ = tr(MakerText::RecoveredAutosavedEdits);
        return true;
    } catch (const std::exception& error) {
        status_ = error.what();
        return false;
    }
}

bool MakerSession::setCameraAngles(std::optional<CameraAngles> angles)
{
    const auto previous = editor_.cameraAngles();
    if (previous == angles) return false;
    if (!angles || angles->valid()) endStroke();
    editor_.setCameraAngles(angles);
    status_ = editor_.status();
    const bool changed = editor_.cameraAngles() != previous;
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setZoom(std::optional<BoardZoom> zoom)
{
    const auto previous = editor_.zoom();
    if (previous == zoom || overworld()) return false;
    if (!zoom || zoom->valid()) endStroke();
    editor_.setZoom(zoom);
    status_ = editor_.status();
    const bool changed = editor_.zoom() != previous;
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setLighting(std::optional<BoardLighting> lighting)
{
    const auto previous = editor_.lighting();
    if (previous == lighting) return false;
    if (!lighting || lighting->valid()) endStroke();
    editor_.setLighting(lighting);
    status_ = editor_.status();
    const bool changed = editor_.lighting() != previous;
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setWaterLook(std::optional<BoardWater> water)
{
    const auto previous = editor_.waterLook();
    if (previous == water) return false;
    if (!water || water->valid()) endStroke();
    editor_.setWaterLook(water);
    status_ = editor_.status();
    const bool changed = editor_.waterLook() != previous;
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setLevelType(LevelType type)
{
    const auto previous = editor_.levelType();
    if (previous == type) return false;
    endStroke();
    editor_.setLevelType(type);
    status_ = editor_.status();
    const bool changed = editor_.levelType() != previous;
    if (changed) updateUnsavedChanges();
    return changed;
}

bool MakerSession::setIslandBiome(IslandBiome biome)
{
    const auto previous = editor_.islandBiome();
    if (previous == biome) return false;
    endStroke();
    editor_.setIslandBiome(biome);
    status_ = editor_.status();
    const bool changed = editor_.islandBiome() != previous;
    if (changed) updateUnsavedChanges();
    return changed;
}

void MakerSession::replaceDraft(Puzzle::Definition definition, std::string name)
{
    endStroke();
    editor_.loadDraft(std::move(definition));
    draftName_ = std::move(name);
    draftId_.reset();
    unsavedChanges_ = false;
    needsSave_ = false;
    ++editRevision_;
    strokeChanged_ = false;
    clearSelection();
    clearTileInspection();
    clearLinkSelection();
    linkLayerIsolated_ = false;
    lastCell_.reset();
    visited_.clear();
}

std::optional<Puzzle> MakerSession::buildPlaytestPuzzle(
    Puzzle::Definition* testedDefinition)
{
    if (overworld()) {
        auto map = buildOverworldPlaytestMap();
        return map ? std::optional { map->board() } : std::nullopt;
    }
    endStroke();
    status_.clear();
    try {
        // A test play shows the islands the draft would be saved with.
        auto definition = editor_.bakedDocumentDefinition();
        auto puzzle =
            Puzzle::loadFromDefinition(definition, "puzzle editor draft");
        if (testedDefinition) *testedDefinition = std::move(definition);
        return puzzle;
    } catch (const std::runtime_error& error) {
        status_ = error.what();
        return std::nullopt;
    }
}

std::optional<OverworldMap> MakerSession::buildOverworldPlaytestMap()
{
    endStroke();
    if (!overworld()) return std::nullopt;
    status_.clear();
    try {
        return OverworldMap::load({}, activeOverworldDraft());
    } catch (const std::runtime_error& error) {
        status_ = error.what();
        return std::nullopt;
    }
}

std::vector<MakerSession::Problem> MakerSession::problems(
    const std::function<bool(std::string_view)>& savedDraftExists,
    const std::function<bool(std::string_view)>& savedDraftIdExists) const
{
    using PortalKey = std::array<uint32_t, 3>;
    using CellOrder = std::array<int, 3>;
    using WiringCell = std::array<int64_t, 3>;
    using WiringOffset = std::array<int64_t, 2>;
    using SelectorKey = std::pair<OverworldScreenId, uint32_t>;
    struct PortalSite {
        std::optional<OverworldScreenId> screen;
        GridPosition3 cell;
        std::optional<PortalKey> group;
    };
    struct SelectorSite {
        std::optional<OverworldScreenId> screen;
        const Puzzle::PuzzleSelector* selector;
    };
    struct WiringSite {
        std::optional<OverworldScreenId> screen;
        GridPosition3 cell;
        TileType tile;
        bool connected = false;
    };
    struct DeviceInputs {
        WiringCell cell;
        TileType tile;
        WiringOffset offset;
        std::span<const GridPosition3> sources;
    };

    bool hasStart = false;
    std::vector<PortalSite> portals;
    std::map<PortalKey, std::size_t> portalGroupSizes;
    std::vector<SelectorSite> selectors;
    std::map<WiringCell, WiringSite> sources;
    std::map<WiringCell, WiringSite> devices;
    std::vector<DeviceInputs> deviceInputs;
    const auto& tiles = validationTiles();
    const auto wiringCell = [](GridPosition3 cell,
                               WiringOffset offset) -> WiringCell {
        return { cell.z, offset[1] + cell.y, offset[0] + cell.x };
    };
    const auto inspect =
        [&](std::optional<OverworldScreenId> screen,
            WiringOffset offset,
            const Puzzle::LayerRows& layers,
            std::span<const Puzzle::Plate> coveredPlates,
            std::span<const Puzzle::Portal> portalsInScreen,
            std::span<const Puzzle::PuzzleSelector> screenSelectors,
            WiringRecords wiring) {
            using Kind = ValidationTile::Kind;
            std::map<CellOrder, std::optional<PortalKey>> portalCells;
            const auto ordered = [](GridPosition3 cell) -> CellOrder {
                return { cell.z, cell.y, cell.x };
            };
            const auto inspectTile = [&](GridPosition3 cell,
                                         ValidationTile tile) {
                switch (tile.kind) {
                case Kind::Portal:
                    portalCells.try_emplace(ordered(cell));
                    break;
                case Kind::Player:
                    hasStart = true;
                    break;
                case Kind::Hero:
                    hasStart |= !screen;
                    break;
                case Kind::SignalSource:
                    sources.try_emplace(
                        wiringCell(cell, offset),
                        WiringSite { screen, cell, tile.type });
                    break;
                case Kind::Device:
                    devices.try_emplace(
                        wiringCell(cell, offset),
                        WiringSite { screen, cell, tile.type });
                    break;
                case Kind::Other:
                    break;
                }
            };
            for (std::size_t z = 0; z < layers.size(); ++z) {
                for (std::size_t y = 0; y < layers[z].size(); ++y) {
                    const auto& row = layers[z][y];
                    for (std::size_t x = 0; x < row.size(); ++x) {
                        const auto tile =
                            tiles[static_cast<unsigned char>(row[x])];
                        inspectTile(
                            { static_cast<int>(x),
                              static_cast<int>(y),
                              static_cast<int>(z) },
                            tile);
                    }
                }
            }
            for (const auto& plate : coveredPlates) {
                inspectTile(
                    plate.cell, { plate.tile, validationTileKind(plate.tile) });
            }
            for (const auto& portal : portalsInScreen) {
                const auto entry = portalCells.find(ordered(portal.cell));
                if (entry == portalCells.end()) continue;
                // Composition replaces color-pair scopes with screen IDs.
                // Explicit overworld IDs match regardless of the screen or
                // color.
                entry->second = portal.overworldPair == 0
                    ? PortalKey { 0,
                                  screen.value_or(portal.scope),
                                  portalColorKey(portal.color) }
                    : PortalKey { portal.overworldPair, 0, 0 };
            }
            for (const auto& [cell, group] : portalCells) {
                const auto [z, y, x] = cell;
                portals.push_back({ screen, { x, y, z }, group });
                if (group) ++portalGroupSizes[*group];
            }
            for (const auto& selector : screenSelectors)
                selectors.push_back({ screen, &selector });
            const auto inspectInputs = [&](auto records, TileType tile) {
                for (const auto& record : records) {
                    if constexpr (requires { record.enemyGate; }) {
                        if (record.enemyGate) continue;
                    }
                    if (!record.pressurePlates.empty()) {
                        deviceInputs.push_back(
                            { wiringCell(record.cell, offset),
                              tile,
                              offset,
                              record.pressurePlates });
                    }
                }
            };
            inspectInputs(wiring.gates, TileType::Gate);
            inspectInputs(wiring.rotators, TileType::RotatorClockwise);
            inspectInputs(wiring.lockPlates, TileType::LockPlate);
            inspectInputs(wiring.minecarts, TileType::Minecart);
            inspectInputs(wiring.pistons, TileType::PistonNorth);
        };

    if (overworld_) {
        const auto& layout = overworld_->layout;
        std::map<OverworldScreenId, WiringOffset> offsets;
        for (const auto& screen : layout.screens) {
            offsets.emplace(
                screen.id,
                WiringOffset { static_cast<int64_t>(screen.slot.x) *
                                   layout.screenWidth,
                               static_cast<int64_t>(screen.slot.y) *
                                   layout.screenHeight });
        }
        // The component definitions already include edits made during a stroke.
        for (const auto& component : overworld_->components) {
            const auto& definition = *component.definition;
            inspect(
                component.screen,
                offsets.at(component.screen),
                definition.layers,
                definition.plates,
                definition.portals,
                definition.selectors,
                { definition.gates,
                  definition.rotators,
                  definition.lockPlates,
                  definition.minecarts,
                  definition.pistons });
        }
    } else {
        inspect(
            std::nullopt,
            {},
            editor_.documentLayers(),
            editor_.coveredPlates(),
            editor_.portals(),
            editor_.selectors(),
            { editor_.gates(),
              editor_.rotators(),
              editor_.lockPlates(),
              editor_.minecarts(),
              editor_.pistons() });
    }

    // Use the authored input lists, which also preserve legacy connections
    // between different colors and explicit coordinates spanning screens.
    for (const auto& inputs : deviceInputs) {
        const auto device = devices.find(inputs.cell);
        if (device == devices.end()) continue;
        const auto deviceTile = device->second.tile;
        if (deviceTile != inputs.tile &&
            !(inputs.tile == TileType::RotatorClockwise &&
              tileTypeIsRotator(deviceTile)) &&
            !(inputs.tile == TileType::PistonNorth && tileTypeIsPiston(deviceTile)))
            continue;
        for (const auto cell : inputs.sources) {
            if (const auto source =
                    sources.find(wiringCell(cell, inputs.offset));
                source != sources.end()) {
                source->second.connected = true;
                device->second.connected = true;
            }
        }
    }

    std::vector<Problem> result;
    if (!hasStart) {
        result.push_back({
            .kind = ProblemKind::MissingPlayerStart,
            .screen = overworld_
                ? std::optional { overworld_->layout.screens.front().id }
                : std::nullopt,
            .message = overworld_
                ? std::string(tr(MakerText::PlaceALorekeeperStartInThe))
                : std::string(tr(MakerText::PlaceAPlayerStartOnThe)),
        });
    }
    for (const auto& portal : portals) {
        const auto count =
            portal.group ? portalGroupSizes.at(*portal.group) : 0;
        if (count == 2) continue;
        result.push_back({
            .kind = ProblemKind::UnpairedPortal,
            .screen = portal.screen,
            .cell = portal.cell,
            .message = count > 2
                ? std::string(tr(MakerText::ThisPortalHasMultipleExitsA))
                : std::string(tr(MakerText::UseConnectToPairThisPortal)),
        });
    }
    for (const auto& [position, source] : sources) {
        if (!source.connected) {
            result.push_back(
                { ProblemKind::UnusedSignalSource,
                  source.screen,
                  source.cell,
                  trf(MakerText::DrivesNoDevices,
                      { { "tile", wiringTileName(source.tile) } }) });
        }
    }
    for (const auto& [position, device] : devices) {
        if (!device.connected) {
            result.push_back(
                { ProblemKind::UnwiredDevice,
                  device.screen,
                  device.cell,
                  trf(MakerText::NoConnectedSignalSource,
                      { { "tile", wiringTileName(device.tile) } }) });
        }
    }

    std::map<std::pair<bool, std::string_view>, bool> availableDrafts;
    std::map<SelectorKey, bool> usableSelectors;
    for (const auto& site : selectors) {
        const auto& selector = *site.selector;
        std::string message;
        const bool stable = selector.draftId.has_value();
        const auto& key = stable ? selector.draftId : selector.draftName;
        if (key) {
            const auto& lookup = stable ? savedDraftIdExists : savedDraftExists;
            if (lookup) {
                const auto [draft, inserted] = availableDrafts.try_emplace(
                    std::pair { stable, std::string_view(*key) }, false);
                if (inserted) draft->second = lookup(*key);
                if (!draft->second) {
                    message = selector.draftName
                        ? trf(MakerText::NamedPuzzleMissing,
                              { { "name", *selector.draftName } })
                        : std::string(
                              tr(MakerText::TheAttachedSavedPuzzleIsMissing));
                }
            }
        } else {
            message = selector.target
                ? tr(MakerText::ReplaceTheLegacyTargetWithA)
                : tr(MakerText::AttachASavedMakerPuzzleTo);
        }
        usableSelectors.emplace(
            SelectorKey { site.screen.value_or(0), selector.id },
            message.empty());
        if (!message.empty()) {
            result.push_back({ ProblemKind::BrokenPuzzleSelector,
                               site.screen,
                               selector.cell,
                               std::move(message) });
        }
    }
    for (const auto& site : selectors) {
        for (const auto prerequisite : site.selector->prerequisites) {
            const auto found =
                usableSelectors.find({ prerequisite.screen, prerequisite.id });
            if (found != usableSelectors.end() && found->second) continue;
            result.push_back({
                .kind = ProblemKind::BrokenPuzzleSelector,
                .screen = site.screen,
                .cell = site.selector->cell,
                .message = found == usableSelectors.end()
                    ? std::string(tr(MakerText::AnUnlockLinkPointsToA))
                    : std::string(tr(MakerText::AnUnlockLinkDependsOnA)),
            });
            break;
        }
    }
    return result;
}

std::optional<GridPosition3> MakerSession::previewCell(GridPosition cell) const
{
    if (overworld()) {
        const GridPosition3 target { cell.x,
                                     cell.y,
                                     static_cast<int>(editor_.activeLayer()) };
        return overworldCell(target) ? std::optional { target } : std::nullopt;
    }
    if (cell.x < 0 || cell.y < 0 ||
        cell.x >= static_cast<int>(editor_.documentWidth()) ||
        cell.y >= static_cast<int>(editor_.documentHeight())) {
        return std::nullopt;
    }
    return GridPosition3 { cell.x,
                           cell.y,
                           static_cast<int>(editor_.activeLayer()) };
}

bool MakerSession::beginStroke(GridPosition cell)
{
    return beginStroke(
        { cell.x, cell.y, static_cast<int>(editor_.activeLayer()) },
        StrokeMode::Brush);
}

std::optional<GridPosition3> MakerSession::previewCell(
    GridPosition3 cell,
    StrokeMode mode) const
{
    if (editor_.groundAssignmentPainting()) {
        // Map names and assignment colors belong to the selected screen.
        if (cell.x < 0 || cell.y < 0 || std::cmp_greater_equal(cell.x, editor_.documentWidth()) ||
            std::cmp_greater_equal(cell.y, editor_.documentHeight()) || mode == StrokeMode::Delete)
            return std::nullopt;
        return groundPaintCell(cell);
    }
    if (placingTileDecoration_ || placingMeshDecoration()) {
        if (overworld()) {
            const auto address = overworldCell(cell);
            if (!address || address->screen == 0) return std::nullopt;
            const auto& definition = *overworldDefinition(address->screen);
            if (editor_.layerLocked() &&
                editor_.activeLayer() >= definition.layers.size())
                return std::nullopt;
            if (address->screen == currentScreen_) {
                const auto target =
                    editor_.resolveEditTarget(address->local, false, false);
                return GridPosition3 { cell.x, cell.y, target.z };
            }
            auto& neighbor = neighborPreviewEditor(address->screen);
            if (placingTileDecoration_)
                neighbor.setTileDecorationBrush(editor_.tileDecorationBrush(), true);
            else
                neighbor.setTool(editor_.tool());
            const auto target =
                neighbor.resolveEditTarget(address->local, false, false);
            return GridPosition3 { cell.x, cell.y, target.z };
        }
        if (!previewCell(xy(cell))) return std::nullopt;
        return editor_.resolveEditTarget(cell, false, false);
    }
    if (overworld()) {
        const auto address = overworldCell(cell);
        if (!address) return std::nullopt;
        const bool deleting = mode == StrokeMode::Delete ||
            (mode == StrokeMode::Brush && tool_ == Tool::Erase);
        if (address->screen == 0) {
            return deleting ? std::nullopt
                            : std::optional { GridPosition3 {
                                  cell.x,
                                  cell.y,
                                  static_cast<int>(editor_.activeLayer()) } };
        }
        const auto& definition = *overworldDefinition(address->screen);
        const bool missingLayer =
            editor_.activeLayer() >= definition.layers.size();
        if (missingLayer &&
            ((mode == StrokeMode::Brush && deleting) ||
             (mode != StrokeMode::Brush && editor_.layerLocked())))
            return std::nullopt;
        if (mode == StrokeMode::Brush) {
            return GridPosition3 { cell.x,
                                   cell.y,
                                   static_cast<int>(editor_.activeLayer()) };
        }
        const auto resolve =
            [&](const PuzzleEditor& editor) -> std::optional<GridPosition3> {
            const bool selector = deleting && !editor.layerLocked() &&
                std::ranges::find(
                    editor.selectors(),
                    address->local,
                    &Puzzle::PuzzleSelector::cell) != editor.selectors().end();
            const auto local = selector
                ? address->local
                : editor.resolveEditTarget(address->local, deleting, !deleting);
            if (local.z < 0 ||
                std::cmp_greater_equal(local.z, editor.documentDepth()))
                return std::nullopt;
            return GridPosition3 { cell.x, cell.y, local.z };
        };
        if (address->screen == currentScreen_) return resolve(editor_);
        // Held modifiers ask for this every frame the pointer rests on a
        // neighbour. Loading the screen into an editor copies and indexes the
        // whole definition, so keep the loaded editor until the screen changes.
        PuzzleEditor& neighbor = neighborPreviewEditor(address->screen);
        neighbor.setSelectedTile(editor_.selectedTile());
        return resolve(neighbor);
    }
    const auto brushCell = previewCell(xy(cell));
    if (!brushCell || mode == StrokeMode::Brush) return brushCell;
    cell = editor_.resolveEditTarget(
        cell, mode == StrokeMode::Delete, mode == StrokeMode::Replace);
    if (cell.z < 0 || std::cmp_greater_equal(cell.z, editor_.documentDepth()))
        return std::nullopt;
    return cell;
}

PuzzleEditor& MakerSession::neighborPreviewEditor(OverworldScreenId screen) const
{
    const auto component = std::ranges::find(overworld_->components, screen, &OverworldComponent::screen);
    if (!neighborPreview_ || neighborPreview_->screen != screen ||
        neighborPreview_->definition != component->definition) {
        neighborPreview_.emplace();
        neighborPreview_->screen = screen;
        neighborPreview_->definition = component->definition;
        neighborPreview_->editor.loadOverworldDraft(*component->definition, screen);
    }
    auto& neighbor = neighborPreview_->editor;
    neighbor.setLayerLocked(editor_.layerLocked());
    neighbor.setActiveLayer(static_cast<int>(editor_.activeLayer()));
    return neighbor;
}

std::vector<Puzzle::Decoration> MakerSession::decorationPlacementPreviews(
    GridPosition3 surfaceCell) const
{
    if ((!placingTileDecoration_ && !placingMeshDecoration()) || tool_ != Tool::Paint) return {};
    if (!overworld()) return editor_.decorationPlacementPreviews(surfaceCell);
    const auto address = overworldCell(surfaceCell);
    if (!address || address->screen == 0) return {};
    if (address->screen == currentScreen_)
        return editor_.decorationPlacementPreviews(address->local);
    auto& neighbor = neighborPreviewEditor(address->screen);
    if (placingMeshDecoration())
        neighbor.setSelectedDecorationModel(editor_.selectedDecorationModel());
    else
        neighbor.setTileDecorationBrush(editor_.tileDecorationBrush(), true);
    auto previews = neighbor.decorationPlacementPreviews(address->local);
    for (auto& decoration : previews) {
        decoration.position.x +=
            static_cast<float>(surfaceCell.x - address->local.x);
        decoration.position.y +=
            static_cast<float>(surfaceCell.y - address->local.y);
    }
    return previews;
}

const std::vector<Puzzle::Decoration>& MakerSession::decorationPlacementPreviewsView(
    GridPosition3 surfaceCell) const
{
    auto& cache = decorationPreviewCache_;
    const DecorationPreviewKey key {
        .revision = editRevision_,
        .strokeEdits = strokeEdits_,
        .cell = surfaceCell,
        .screen = currentScreen_,
        .tool = tool_,
        .placingTile = placingTileDecoration_,
        .placingMesh = placingMeshDecoration(),
        .layerLocked = editor_.layerLocked(),
        .activeLayer = static_cast<uint32_t>(editor_.activeLayer()),
        .brush = editor_.tileDecorationBrush(),
    };
    if (cache.key != key || cache.model != editor_.selectedDecorationModel()) {
        cache.previews = decorationPlacementPreviews(surfaceCell);
        cache.key = key;
        cache.model = editor_.selectedDecorationModel();
    }
    return cache.previews;
}

bool MakerSession::beginStroke(GridPosition3 cell, StrokeMode mode)
{
    if ((mode == StrokeMode::Brush && tool_ != Tool::Paint &&
         tool_ != Tool::Erase) ||
        (editor_.decorationToolActive() && !placingTileDecoration_) ||
        !previewCell(cell, mode) || strokeActive()) {
        return false;
    }
    if (overworld_) {
        overworldBeforeStroke_ = *overworld_;
        overworldVisited_.clear();
        status_.clear();
    } else {
        if (!editor_.beginStroke()) return false;
        visited_.assign(
            static_cast<std::size_t>(editor_.documentWidth()) *
                editor_.documentHeight(),
            false);
    }
    strokeMode_ = mode;
    strokeAnchor_ = xy(cell);
    (void)continueStroke(cell, false);
    return true;
}

bool MakerSession::continueStroke(std::optional<GridPosition> cell)
{
    return continueStroke(
        cell ? std::optional { GridPosition3 {
                   cell->x, cell->y, static_cast<int>(editor_.activeLayer()) } }
             : std::nullopt,
        false);
}

bool MakerSession::continueStroke(
    std::optional<GridPosition3> cell,
    bool straight)
{
    if (!strokeActive() || groundMaskStrokeActive() || editor_.transformingSelectedDecoration()) {
        return false;
    }
    if (!cell || !previewCell(xy(*cell))) {
        lastCell_.reset();
        return false;
    }
    const GridPosition column = straight
        ? EditorInteraction::constrainToAxis(strokeAnchor_, xy(*cell))
        : xy(*cell);
    if (lastCell_ == column) {
        return false;
    }

    bool changed = false;
    if (lastCell_) {
        for (const GridPosition crossed :
             EditorInteraction::gridLine(*lastCell_, column)) {
            changed = visitCell({ crossed.x, crossed.y, cell->z }) || changed;
        }
    } else {
        changed = visitCell({ column.x, column.y, cell->z });
    }
    lastCell_ = column;
    strokeChanged_ |= changed;
    return changed;
}

bool MakerSession::endStroke()
{
    if (editor_.transformingSelectedDecoration()) return endSelectedDecorationTransform();
    if (groundMaskStrokeActive()) return finishGroundMaskStroke();
    lastCell_.reset();
    if (overworld_) {
        auto before = std::exchange(overworldBeforeStroke_, std::nullopt);
        const bool changed = std::exchange(strokeChanged_, false);
        if (before && changed) recordOverworldChange(std::move(*before));
        return changed;
    }
    strokeChanged_ = false;
    const bool changed = editor_.endStroke();
    if (changed) updateUnsavedChanges();
    return changed;
}

void MakerSession::updateUnsavedChanges()
{
    if (overworld_) {
        auto before = *overworld_;
        if (updateOverworldDefinition(
                currentScreen_, editor_.documentDefinition())) {
            recordOverworldChange(std::move(before));
        }
        return;
    }
    unsavedChanges_ = editor_.dirty();
    ++editRevision_;
}

void MakerSession::commitRegionEdit()
{
    if (!overworld_) {
        updateUnsavedChanges();
        return;
    }

    auto before = *overworld_;
    const auto& original = *overworldDefinition(currentScreen_);
    auto edited = editor_.documentDefinition();
    std::set<uint32_t> remainingIds;
    for (const auto& selector : edited.selectors)
        remainingIds.insert(selector.id);
    std::set<std::pair<OverworldScreenId, uint32_t>> deleted;
    for (const auto& selector : original.selectors) {
        if (!remainingIds.contains(selector.id))
            deleted.emplace(currentScreen_, selector.id);
    }
    if (!updateOverworldDefinition(currentScreen_, std::move(edited))) return;

    pruneSelectorConnections(deleted);
    if (hasOverworldPlayer(*overworldDefinition(currentScreen_))) {
        removeOverworldPlayerFromOtherScreens(currentScreen_);
    }
    recordOverworldChange(std::move(before));
}

bool MakerSession::visitCell(GridPosition3 cell)
{
    ++strokeEdits_;
    if (overworld_) return visitOverworldCell(cell);
    const std::size_t index =
        static_cast<std::size_t>(cell.y) * editor_.documentWidth() +
        static_cast<std::size_t>(cell.x);
    if (visited_[index]) {
        return false;
    }
    const auto target = previewCell(cell, strokeMode_);
    if (!target) return false;
    visited_[index] = true;
    editor_.clearStatus();
    status_.clear();
    const bool deleting = strokeMode_ == StrokeMode::Delete ||
        (strokeMode_ == StrokeMode::Brush && tool_ == Tool::Erase);
    const bool changed = editor_.groundAssignmentPainting()
        ? editor_.paintGroundSplat(*target)
        : placingTileDecoration_
        ? editTileDecorations(editor_, *target, deleting)
        : deleting ? editor_.eraseCell(*target)
                   : editor_.paintCell(*target);
    if (!changed && status_.empty()) {
        status_ = editor_.status();
    }
    if (changed && !placingTileDecoration_ && !editor_.groundAssignmentPainting() && !deleting)
        advanceRandomTileVariation();
    return changed;
}

bool MakerSession::editTileDecorations(
    PuzzleEditor& editor,
    GridPosition3 surfaceCell,
    bool deleting)
{
    if (!deleting) return editor.placeDecoration(surfaceCell);
    const auto brush = editor_.tileDecorationBrush();
    // The wooden Fence stands at its wall's foot; a ground fence on the tile.
    const bool fences = TileDecorations::isSectionStyle(brush.style);
    const bool ground = TileDecorations::isGroundFence(brush.style);
    const float elevation = static_cast<float>(
        surfaceCell.z - (fences && !ground && !editor.layerLocked() ? 1 : 0));
    const auto nearby = [&](const Puzzle::Decoration& decoration) {
        const auto position = decoration.position;
        const float margin = fences ? 0.12f : 0.0f;
        return std::abs(position.z - elevation) < 0.001f &&
            position.x >= static_cast<float>(surfaceCell.x) - margin &&
            position.x <= static_cast<float>(surfaceCell.x + 1) + margin &&
            position.y >= static_cast<float>(surfaceCell.y) - margin &&
            position.y <= static_cast<float>(surfaceCell.y + 1) + margin;
    };
    bool changed = false;
    for (std::size_t i = editor.decorations().size(); i-- > 0;) {
        const auto& decoration = editor.decorations()[i];
        if (!nearby(decoration)) continue;
        const bool remove = fences
            ? TileDecorations::isFenceSlats(decoration.model) &&
                TileDecorations::isGroundFence(
                    TileDecorations::brushForModel(decoration.model)->style) == ground
            : TileDecorations::isTileDecoration(decoration.model) &&
                !TileDecorations::isFenceSlats(decoration.model) &&
                !TileDecorations::isFencePost(decoration.model);
        if (remove && editor.selectDecoration(i))
            changed = editor.deleteSelectedDecoration() || changed;
    }
    if (fences) {
        for (std::size_t i = editor.decorations().size(); i-- > 0;) {
            const auto& post = editor.decorations()[i];
            if (!TileDecorations::isFencePost(post.model) || !nearby(post))
                continue;
            const bool used = std::ranges::any_of(
                editor.decorations(), [&](const Puzzle::Decoration& section) {
                    if (!TileDecorations::isFenceSlats(section.model) ||
                        std::abs(section.position.z - post.position.z) >=
                            0.001f)
                        return false;
                    const float yaw =
                        degreesToRadians(section.rotationDegrees.z);
                    const Vec2 halfSpan {
                        std::cos(yaw) * section.scale.x * 0.5f,
                        std::sin(yaw) * section.scale.x * 0.5f
                    };
                    const Vec2 center { section.position.x,
                                        section.position.y };
                    const Vec2 position { post.position.x, post.position.y };
                    const Vec2 first = center - halfSpan - position;
                    const Vec2 second = center + halfSpan - position;
                    return dot(first, first) < 0.000001f ||
                        dot(second, second) < 0.000001f;
                });
            if (!used && editor.selectDecoration(i))
                changed = editor.deleteSelectedDecoration() || changed;
        }
    }
    editor.clearDecorationSelection();
    editor.setTileDecorationBrush(brush, true);
    if (tool_ == Tool::Erase) editor.cancelDecorationPlacement();
    if (!changed) status_ = tr(MakerText::NoTileDecorationsToEraseHere);
    return changed;
}

bool MakerSession::visitOverworldCell(GridPosition3 cell)
{
    const auto target = previewCell(cell, strokeMode_);
    if (!target || !overworldVisited_.emplace(cell.x, cell.y).second)
        return false;
    auto address = *overworldCell(*target);
    auto& layout = overworld_->layout;
    const bool deleting = strokeMode_ == StrokeMode::Delete ||
        (strokeMode_ == StrokeMode::Brush && tool_ == Tool::Erase);
    std::optional<Puzzle::Fence> borderFence;
    if (tileTypeIsFence(editor_.selectedTile()) && !placingTileDecoration_ &&
        !placingSelector_ && !editor_.groundAssignmentPainting()) {
        // At a seam the same edge can belong to the other screen. Redirect
        // an erase to its owner, and never grow a screen to paint a duplicate.
        const auto side = fenceEdgeOffset(editor_.selectedTile());
        const auto neighbor = overworldCell({ target->x + side.x, target->y + side.y, target->z });
        if (neighbor && neighbor->screen != 0 && neighbor->screen != address.screen) {
            const Puzzle::Fence opposite { neighbor->local, rotateTileType(editor_.selectedTile(), 2) };
            const auto& edges = overworldDefinition(neighbor->screen)->fences;
            if (std::ranges::find(edges, opposite) != edges.end()) {
                if (!deleting) return false;
                address = *neighbor;
                borderFence = opposite;
            }
        }
    }
    const bool creating = address.screen == 0;
    if (creating) {
        OverworldScreenId latest = 0;
        std::size_t depth = 2;
        for (const auto& screen : layout.screens) {
            latest = std::max(latest, screen.id);
            depth =
                std::max(depth, overworldDefinition(screen.id)->layers.size());
        }
        for (const auto& archived : *overworld_->archivedScreens)
            latest = std::max(latest, archived.screen);
        if (!repositoryArchivedScreenIds_.empty())
            latest = std::max(latest, repositoryArchivedScreenIds_.back());
        if (depth > overworldLayerCapacity(layout, address.slot)) {
            status_ = tr(MakerText::TheOverworldCannotExpandBeyondThe);
            return false;
        }
        address.screen = latest + 1;
        // A legacy archive may already use UINT32_MAX with gaps below it.
        if (address.screen == 0) {
            std::set<OverworldScreenId> used(
                repositoryArchivedScreenIds_.begin(),
                repositoryArchivedScreenIds_.end());
            for (const auto& screen : layout.screens)
                used.insert(screen.id);
            for (const auto& archived : *overworld_->archivedScreens)
                used.insert(archived.screen);
            address.screen = 1;
            for (const auto id : used) {
                if (id != address.screen) break;
                ++address.screen;
            }
            if (address.screen == 0) {
                status_ = tr(MakerText::AllOverworldScreenIDsAreIn);
                return false;
            }
        }
    }
    std::optional<PuzzleEditor> otherEditor;
    if (address.screen != currentScreen_) {
        otherEditor.emplace();
        otherEditor->enableExplicitLinkEditing();
        otherEditor->setHistoryLimits({ .maxRecords = 0 });
        const auto* current = overworldDefinition(currentScreen_);
        otherEditor->loadOverworldDraft(
            creating ? emptyOverworldComponent(
                           layout.screenWidth,
                           layout.screenHeight,
                           std::max<std::size_t>(2, current->layers.size()),
                           current->waterLayer)
                     : *overworldDefinition(address.screen),
            address.screen);
        otherEditor->setSelectedTile(editor_.selectedTile());
        otherEditor->rotateSelectedTile(
            static_cast<int>(editor_.selectedTileQuarterTurns()));
        otherEditor->setSelectedGroundRock(editor_.selectedGroundRock());
        if (placingTileDecoration_) {
            otherEditor->setLayerLocked(editor_.layerLocked());
            otherEditor->setActiveLayer(
                static_cast<int>(editor_.activeLayer()));
            otherEditor->setTileDecorationBrush(
                editor_.tileDecorationBrush(), true);
        }
    }
    PuzzleEditor& editor = otherEditor ? *otherEditor : editor_;
    const auto oldDepth = editor.documentDepth();
    editor.clearStatus();
    const bool selectorPlacement = !deleting && placingSelector_;
    bool changed = false;
    std::optional<Puzzle::SelectorRef> deletedSelector;
    if (borderFence) {
        changed = editor.eraseFence(*borderFence);
    } else if (editor.groundAssignmentPainting()) {
        changed = editor.paintGroundSplat(address.local);
    } else if (placingTileDecoration_) {
        changed = editTileDecorations(editor, address.local, deleting);
        if (changed && otherEditor && !deleting)
            editor_.setTileDecorationBrush(editor.tileDecorationBrush(), true);
    } else if (deleting) {
        const auto& selectors = editor.selectors();
        const auto selector = std::ranges::find(
            selectors, address.local, &Puzzle::PuzzleSelector::cell);
        if (selector != selectors.end() && !tileTypeIsFence(editor.selectedTile())) {
            deletedSelector =
                Puzzle::SelectorRef { address.screen, selector->id };
            (void)editor.selectSelector(
                static_cast<std::size_t>(selector - selectors.begin()));
            changed = editor.deleteSelectedSelector();
        } else {
            changed = editor.eraseCell(address.local);
        }
    } else if (selectorPlacement) {
        changed = editor.placeSelector(address.local);
    } else {
        changed = editor.paintCell(address.local);
    }

    if (!changed) {
        if (!editor.status().empty()) status_ = editor.status();
        return false;
    }
    if (!acceptLayerGrowth(editor, address.slot, oldDepth)) return false;
    if (creating) {
        layout.screens.push_back({
            .id = address.screen,
            .file = "screen" + std::to_string(address.screen) + ".scr",
            .slot = address.slot,
        });
        overworld_->components.push_back({
            .screen = address.screen,
            .definition = std::make_shared<const Puzzle::Definition>(
                editor.documentDefinition()),
        });
        status_ =
            trf(MakerText::CreatedOverworldScreen,
                { { "screen", address.screen } });
    } else if (!updateOverworldDefinition(
                   address.screen, editor.documentDefinition())) {
        return false;
    }
    if (deletedSelector)
        pruneSelectorConnections(
            { { deletedSelector->screen, deletedSelector->id } });

    if (!deleting && !selectorPlacement && !placingTileDecoration_ && !editor.groundAssignmentPainting() &&
        editor.selectedTile() == TileType::Player) {
        removeOverworldPlayerFromOtherScreens(address.screen);
    }
    if (!deleting && !selectorPlacement && !placingTileDecoration_ && !editor.groundAssignmentPainting())
        advanceRandomTileVariation();
    return true;
}

} // namespace sokoban
