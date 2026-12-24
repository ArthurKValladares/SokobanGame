#include "engine/MakerSession.hpp"

#include "engine/EditorParts.hpp"
#include "engine/MakerSessionParts.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

// The screens of an overworld: where they are, the archive of those taken off
// the map, and the history of all of them together.
namespace sokoban {
namespace {

int floorDivide(int value, int divisor)
{
    return value / divisor - (value % divisor < 0 ? 1 : 0);
}

int positiveRemainder(int value, int divisor)
{
    const int remainder = value % divisor;
    return remainder < 0 ? remainder + divisor : remainder;
}

} // namespace

const OverworldLayout& MakerSession::overworldLayout() const
{
    static const OverworldLayout empty;
    return overworld_ ? overworld_->layout : empty;
}

OverworldSlot MakerSession::currentScreenSlot() const
{
    const auto* screen = findIn(overworldLayout().screens, currentScreen_, &OverworldScreenSpec::id);
    return screen ? screen->slot : OverworldSlot {};
}

const Puzzle::Definition* MakerSession::overworldDefinition(OverworldScreenId screen) const
{
    const auto* component = overworldComponent(screen);
    return component ? component->definition.get() : nullptr;
}

std::optional<MakerSession::OverworldCell> MakerSession::overworldCell(
    GridPosition3 cell, bool visibleOnly) const
{
    if (!overworld_ || cell.z < 0) return std::nullopt;
    const auto& layout = overworld_->layout;
    const int width = static_cast<int>(layout.screenWidth);
    const int height = static_cast<int>(layout.screenHeight);
    const GridPosition screensAway { floorDivide(cell.x, width), floorDivide(cell.y, height) };
    if (visibleOnly && !showFullOverworld_ && screensAway != GridPosition {}) return std::nullopt;
    const auto current = currentScreenSlot();
    const auto x = static_cast<int64_t>(current.x) + screensAway.x;
    const auto y = static_cast<int64_t>(current.y) + screensAway.y;
    if (!std::in_range<int>(x) || !std::in_range<int>(y)) return std::nullopt;
    const OverworldSlot slot { static_cast<int>(x), static_cast<int>(y) };
    const auto* screen = findIn(layout.screens, slot, &OverworldScreenSpec::slot);
    // The picking plane is unbounded. Grow only into slots touching an
    // existing screen, including diagonals, wherever it is on the map.
    if (visibleOnly && !screen &&
        std::ranges::none_of(layout.screens, [&](const auto& other) { return slotsMeet(slot, other.slot); }))
        return std::nullopt;
    return OverworldCell {
        .slot = slot,
        .local = { positiveRemainder(cell.x, width), positiveRemainder(cell.y, height), cell.z },
        .screen = screen ? screen->id : 0,
    };
}

std::optional<MakerSession::OverworldCell> MakerSession::screenCell(
    GridPosition3 cell, bool visibleOnly) const
{
    const auto address = overworldCell(cell, visibleOnly);
    return address && address->screen != 0 ? address : std::nullopt;
}

std::optional<MakerSession::OverworldCell> MakerSession::fenceAcross(
    GridPosition3 cell, TileType side, bool visibleOnly) const
{
    const auto own = overworldCell(cell, visibleOnly);
    const auto other = screenCell(cell + fenceEdgeOffset(side), visibleOnly);
    return own && other && other->screen != own->screen &&
            contains(overworldDefinition(other->screen)->fences,
                Puzzle::Fence { other->local, rotateTileType(side, 2) })
        ? other : std::nullopt;
}

PuzzleEditor* MakerSession::neighborEditor(OverworldScreenId screen) const
{
    // Hovering asks for this every frame that the pointer rests on a neighbor.
    // Loading a screen into an editor copies and indexes all of it, so keep
    // the loaded editor until the screen changes.
    const auto& definition = overworldComponent(screen)->definition;
    if (editor_.layerLocked() && editor_.activeLayer() >= definition->layers.size()) return nullptr;
    if (!neighborPreview_ || neighborPreview_->screen != screen || neighborPreview_->definition != definition) {
        neighborPreview_.emplace();
        neighborPreview_->screen = screen;
        neighborPreview_->definition = definition;
        neighborPreview_->editor.loadOverworldDraft(*definition, screen);
    }
    auto& neighbor = neighborPreview_->editor;
    neighbor.setLayerLocked(editor_.layerLocked());
    neighbor.setActiveLayer(static_cast<int>(editor_.activeLayer()));
    neighbor.setSelectedTile(editor_.selectedTile());
    if (placingTileDecoration_) {
        neighbor.setTileDecorationBrush(editor_.tileDecorationBrush(), true);
    } else if (placingMeshDecoration()) {
        if (neighbor.selectedDecorationModel() != editor_.selectedDecorationModel())
            neighbor.setSelectedDecorationModel(editor_.selectedDecorationModel());
        neighbor.setTool(editor_.tool());
    }
    return &neighbor;
}

void MakerSession::toggleFullOverworld()
{
    endStroke();
    showFullOverworld_ = !showFullOverworld_;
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
    editor_.loadOverworldDraft(*overworldDefinition(currentScreen_), currentScreen_);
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
        if (endpoint && isOverworldPortal(*endpoint)) {
            // It is still the same portal, whose cell counts from here now.
            const auto moved = overworldLayout().screenOrigin(previous, currentScreenSlot());
            selectedLinkEndpoint_ = { endpoint->cell + moved, endpoint->kind };
        }
    }
    status_ = trf(MakerText::SelectedOverworldScreen, { { "screen", screen } });
    return true;
}

bool MakerSession::moveOverworldScreen(OverworldScreenId screen, OverworldSlot destination)
{
    endStroke();
    if (!overworld_) return false;
    if (!overworldDefinition(screen)) return refuse(MakerText::ThatOverworldScreenNoLongerExists);
    if (contains(overworld_->layout.screens, destination, &OverworldScreenSpec::slot))
        return refuse(MakerText::ChooseAnEmptyOverworldSlot);
    auto draft = activeOverworldDraft();
    findIn(draft.layout->screens, screen, &OverworldScreenSpec::id)->slot = destination;
    if (!validateOverworldEdit(draft)) return false;

    cancelMove();
    auto before = *overworld_;
    overworld_->layout = std::move(*draft.layout);
    clearLinkSelection();
    recordOverworldChange(std::move(before));
    status_ = trf(MakerText::MovedOverworldScreen, { { "screen", screen } });
    return true;
}

// The archive.

bool MakerSession::deleteOverworldScreen(OverworldScreenId screen)
{
    endStroke();
    if (!overworldDefinition(screen)) return refuse(MakerText::ThatOverworldScreenNoLongerExists);
    if (overworld_->layout.screens.size() == 1) return refuse(MakerText::TheOverworldNeedsAtLeastOne);

    const OverworldComponent removed = *overworldComponent(screen);
    auto draft = activeOverworldDraft();
    std::erase_if(draft.layout->screens, [&](const auto& spec) { return spec.id == screen; });
    std::erase_if(draft.definitions, [&](const auto& component) { return component.screen == screen; });
    makerSessionParts::unlinkScreen(removed.draftOverride(), draft.definitions);
    if (!validateOverworldEdit(draft)) return false;

    cancelMove();
    const OverworldSlot slot = currentScreenSlot();
    auto before = *overworld_;
    overworld_->layout = std::move(*draft.layout);
    overworld_->editArchive().push_back(removed);
    std::erase_if(overworld_->components, [&](const auto& component) { return component.screen == screen; });
    bool refreshCurrent = screen == currentScreen_;
    for (auto& component : draft.definitions) {
        refreshCurrent |= updateOverworldDefinition(component.screen, std::move(component.definition)) &&
            component.screen == currentScreen_;
    }
    if (screen == currentScreen_) {
        currentScreen_ = std::ranges::min(overworld_->layout.screens, {}, [&](const OverworldScreenSpec& spec) {
            return std::pair { gridDistance(spec.slot - slot, {}), spec.id };
        }).id;
        clearSelection();
        clearTileInspection();
    }
    if (refreshCurrent) restoreCurrentOverworldScreen();
    clearLinkSelection();
    if (selectedPuzzleSelectorSource_ && selectedPuzzleSelectorSource_->screen == screen)
        clearPuzzleSelectorSource();
    recordOverworldChange(std::move(before));
    status_ = trf(MakerText::ArchivedOverworldScreen, { { "screen", screen } });
    if (editorParts::containsPlayer(*removed.definition)) {
        status_ += ' ';
        status_ += tr(MakerText::PlaceANewLorekeeperStartBefore);
    }
    return true;
}

std::vector<OverworldScreenId> MakerSession::archivedOverworldScreens() const
{
    if (!overworld_) return {};
    std::set<OverworldScreenId> ids(
        repositoryArchivedScreenIds_.begin(), repositoryArchivedScreenIds_.end());
    for (const auto& component : *overworld_->archivedScreens) ids.insert(component.screen);
    for (const auto& component : overworld_->components) ids.erase(component.screen);
    return { ids.begin(), ids.end() };
}

void MakerSession::setRepositoryArchivedScreenIds(std::vector<OverworldScreenId> ids)
{
    std::erase(ids, 0U);
    std::ranges::sort(ids);
    const auto repeated = std::ranges::unique(ids);
    ids.erase(repeated.begin(), repeated.end());
    repositoryArchivedScreenIds_ = std::move(ids);
}

bool MakerSession::hasLocalArchivedScreen(OverworldScreenId screen) const
{
    return overworld_ && contains(*overworld_->archivedScreens, screen, &OverworldComponent::screen);
}

bool MakerSession::restoreOverworldScreen(OverworldScreenId screen, OverworldSlot destination)
{
    if (!overworld_) return false;
    const auto* archived = findIn(*overworld_->archivedScreens, screen, &OverworldComponent::screen);
    if (!archived) return refuse(MakerText::ThatOverworldScreenIsNoLonger);
    return restoreArchivedScreen(archived->draftOverride(), destination);
}

bool MakerSession::restoreOverworldScreen(OverworldDefinitionOverride source, OverworldSlot destination)
{
    if (!overworld_) return false;
    // The draft's own copy may have been edited since.
    if (hasLocalArchivedScreen(source.screen)) return restoreOverworldScreen(source.screen, destination);
    return restoreArchivedScreen(std::move(source), destination);
}

bool MakerSession::restoreArchivedScreen(OverworldDefinitionOverride restored, OverworldSlot destination)
{
    endStroke();
    const auto screen = restored.screen;
    if (!screen || overworldDefinition(screen))
        return refuse(MakerText::ThatOverworldScreenIDIsUnavailable);
    if (contains(overworld_->layout.screens, destination, &OverworldScreenSpec::slot))
        return refuse(MakerText::ChooseAnEmptyOverworldSlot);
    auto draft = activeOverworldDraft();
    const auto notes = makerSessionParts::fitRestoredScreen(draft, restored);
    draft.layout->screens.push_back(
        { .id = screen, .file = overworldScreenFilename(screen), .slot = destination });
    draft.definitions.push_back(std::move(restored));
    if (!validateOverworldEdit(draft)) return false;

    cancelMove();
    auto before = *overworld_;
    auto component = OverworldComponent::fromDraft(std::move(draft.definitions.back()));
    if (const auto* archived = findIn(*before.archivedScreens, screen, &OverworldComponent::screen)) {
        // What comes back as it was stays shared with the history.
        if (*archived->definition == *component.definition) component = *archived;
        std::erase_if(overworld_->editArchive(), [&](const auto& entry) { return entry.screen == screen; });
    }
    overworld_->components.push_back(std::move(component));
    overworld_->layout = std::move(*draft.layout);
    currentScreen_ = screen;
    clearSelection();
    clearTileInspection();
    clearPuzzleSelectorSource();
    restoreCurrentOverworldScreen();
    recordOverworldChange(std::move(before));
    status_ = trf(MakerText::RestoredOverworldScreen, { { "screen", screen } }) + notes;
    return true;
}

// Above every other screen's, those in the archives included, or the lowest
// that is free once those run out. Zero when there is none.
OverworldScreenId MakerSession::unusedScreenId() const
{
    std::set<OverworldScreenId> used(
        repositoryArchivedScreenIds_.begin(), repositoryArchivedScreenIds_.end());
    for (const auto& component : overworld_->components) used.insert(component.screen);
    for (const auto& component : *overworld_->archivedScreens) used.insert(component.screen);
    if (const OverworldScreenId next = *used.rbegin() + 1; next != 0) return next;
    // A legacy archive may already use UINT32_MAX with gaps below it.
    OverworldScreenId free = 1;
    for (const auto id : used) {
        if (id != free) break;
        ++free;
    }
    return free;
}

// Editing the screens.

OverworldDefinitionOverride MakerSession::OverworldComponent::draftOverride() const
{
    return { screen, *definition, sourceFingerprint };
}

MakerSession::OverworldComponent MakerSession::OverworldComponent::fromDraft(OverworldDefinitionOverride draft)
{
    return { draft.screen, std::make_shared<const Puzzle::Definition>(std::move(draft.definition)),
        std::move(draft.sourceFingerprint) };
}

std::vector<MakerSession::OverworldComponent>& MakerSession::OverworldState::editArchive()
{
    if (archivedScreens.use_count() != 1)
        archivedScreens = std::make_shared<std::vector<OverworldComponent>>(*archivedScreens);
    return *archivedScreens;
}

OverworldDraftOverride MakerSession::activeOverworldDraft() const
{
    if (!overworld_) return {};
    OverworldDraftOverride draft { .layout = overworld_->layout };
    draft.definitions.reserve(overworld_->components.size());
    for (const auto& component : overworld_->components) draft.definitions.push_back(component.draftOverride());
    return draft;
}

OverworldDraftOverride MakerSession::overworldDraft() const
{
    auto draft = activeOverworldDraft();
    if (!overworld_) return draft;
    draft.archivedScreens.reserve(overworld_->archivedScreens->size());
    for (const auto& component : *overworld_->archivedScreens)
        draft.archivedScreens.push_back(component.draftOverride());
    return draft;
}

bool MakerSession::validateOverworldEdit(const OverworldDraftOverride& draft)
{
    try {
        OverworldMap::validateDraft(draft);
        return true;
    } catch (const std::runtime_error& error) {
        return refuse(error.what());
    }
}

bool MakerSession::updateOverworldDefinition(OverworldScreenId screen, Puzzle::Definition definition)
{
    auto* component = findIn(overworld_->components, screen, &OverworldComponent::screen);
    if (!component || *component->definition == definition) return false;
    component->replace(std::move(definition));
    return true;
}

bool MakerSession::editOverworldScreen(OverworldScreenId screen, Puzzle::Definition definition)
{
    auto before = *overworld_;
    if (!updateOverworldDefinition(screen, std::move(definition))) return false;
    if (screen == currentScreen_) restoreCurrentOverworldScreen();
    recordOverworldChange(std::move(before));
    return true;
}

void MakerSession::editOverworldScreens(const auto& affected, const auto& edit)
{
    bool refreshCurrent = false;
    for (auto& component : overworld_->components) {
        if (!affected(std::as_const(component))) continue;
        auto definition = *component.definition;
        edit(definition);
        component.replace(std::move(definition));
        refreshCurrent |= component.screen == currentScreen_;
    }
    if (refreshCurrent) restoreCurrentOverworldScreen();
}

void MakerSession::removePlayerFromOtherScreens(OverworldScreenId screen)
{
    editOverworldScreens(
        [&](const OverworldComponent& component) {
            return component.screen != screen && editorParts::containsPlayer(*component.definition);
        },
        [](Puzzle::Definition& definition) { editorParts::removePlayer(definition); });
}

void MakerSession::pruneSelectorConnections(const SelectorSet& deleted)
{
    if (deleted.empty()) return;
    if (selectedPuzzleSelectorSource_ && deleted.contains(*selectedPuzzleSelectorSource_))
        clearPuzzleSelectorSource();
    editOverworldScreens(
        [&](const OverworldComponent& component) {
            return std::ranges::any_of(component.definition->selectors, [&](const auto& selector) {
                return std::ranges::any_of(selector.prerequisites,
                    [&](Puzzle::SelectorRef source) { return deleted.contains(source); });
            });
        },
        [&](Puzzle::Definition& definition) { makerSessionParts::dropPrerequisites(definition, deleted); });
}

void MakerSession::recordOverworldChange(OverworldState before)
{
    constexpr auto limits = PuzzleEditor::HistoryLimits {};
    overworld_->maskHistoryBytes = changedMaskBytes(before, *overworld_);
    overworld_->revision = ++nextOverworldRevision_;
    overworldUndo_.push_back(std::move(before));
    if (overworldUndo_.size() > limits.maxRecords) overworldUndo_.erase(overworldUndo_.begin());
    // Keep at least the most recent whole stroke, including a large brush
    // across multiple screens. Evict only complete older undo transactions.
    if (auto bytes = overworld_->maskHistoryBytes) {
        for (std::size_t i = overworldUndo_.size() - 1; i > 0; --i) {
            bytes += overworldUndo_[i].maskHistoryBytes;
            if (bytes <= limits.maxBytes) continue;
            overworldUndo_.erase(overworldUndo_.begin(), overworldUndo_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    overworldRedo_.clear();
    unsavedChanges_ = true;
    ++editRevision_;
}

bool MakerSession::stepOverworldHistory(std::vector<OverworldState>& from, std::vector<OverworldState>& to)
{
    if (from.empty()) return false;
    to.push_back(std::exchange(*overworld_, std::move(from.back())));
    from.pop_back();
    clearPuzzleSelectorSource();
    restoreCurrentOverworldScreen();
    unsavedChanges_ = overworld_->revision != savedOverworldRevision_;
    ++editRevision_;
    return true;
}

} // namespace sokoban
