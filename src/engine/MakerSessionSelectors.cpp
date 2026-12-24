#include "engine/MakerSession.hpp"

#include "engine/EditorParts.hpp"
#include "engine/text/MakerText.hpp"

#include <utility>

// What an overworld's puzzle selectors open and wait for, and the text of
// lecterns.
namespace sokoban {

void MakerSession::selectPuzzleSelectorBrush()
{
    if (!overworld()) return;
    startTool(Tool::Paint);
    cancelMove();
    placingSelector_ = true;
}

const Puzzle::PuzzleSelector* MakerSession::puzzleSelectorAt(GridPosition3 cell, bool visibleOnly) const
{
    return overworldRecordAt(&Puzzle::Definition::selectors, cell, visibleOnly);
}

const Puzzle::PuzzleSelector* MakerSession::puzzleSelector(Puzzle::SelectorRef reference) const
{
    const auto* definition = overworldDefinition(reference.screen);
    return definition ? findIn(definition->selectors, reference.id, &Puzzle::PuzzleSelector::id) : nullptr;
}

std::optional<GridPosition3> MakerSession::puzzleSelectorCell(
    Puzzle::SelectorRef reference, bool visibleOnly) const
{
    if (visibleOnly && !showFullOverworld_ && reference.screen != currentScreen_) return std::nullopt;
    const auto* selector = puzzleSelector(reference);
    if (!selector) return std::nullopt;
    const auto& layout = overworldLayout();
    const auto* screen = findIn(layout.screens, reference.screen, &OverworldScreenSpec::id);
    return selector->cell + layout.screenOrigin(screen->slot, currentScreenSlot());
}

bool MakerSession::attachSelectorPuzzle(GridPosition3 cell,
    std::optional<std::string> draftName, std::optional<std::string> draftId)
{
    endStroke();
    if ((draftName && draftName->empty()) || (draftId && draftId->empty()))
        return refuse(MakerText::ChooseASavedMakerPuzzle);
    const auto address = screenCell(cell);
    if (!address) return false;
    auto definition = *overworldDefinition(address->screen);
    auto* selector = editorParts::recordAt(definition.selectors, address->local);
    if (!selector) return false;
    if (selector->draftName == draftName && selector->draftId == draftId && !selector->target) return true;
    const bool attached = draftName || draftId;
    selector->target.reset();
    selector->draftName = draftName;
    selector->draftId = std::move(draftId);
    editOverworldScreen(address->screen, std::move(definition));
    status_ = draftName
        ? trf(MakerText::AttachedName, { { "name", *draftName } })
        : std::string(tr(attached ? MakerText::AttachedSavedPuzzle : MakerText::RemovedPuzzleAttachment));
    return true;
}

// Which selectors have to be completed before another can be entered.

std::optional<GridPosition3> MakerSession::selectedPuzzleSelectorSource() const
{
    return selectedPuzzleSelectorSource_
        ? puzzleSelectorCell(*selectedPuzzleSelectorSource_, false) : std::nullopt;
}

void MakerSession::clearPuzzleSelectorSource()
{
    selectedPuzzleSelectorSource_.reset();
}

std::vector<MakerSession::SelectorConnection> MakerSession::puzzleSelectorConnections(bool visibleOnly) const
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

void MakerSession::collectPuzzleSelectorConnections(bool visibleOnly, auto& connections) const
{
    if (!overworld_) return;
    for (const auto& component : overworld_->components) {
        for (const auto& selector : component.definition->selectors) {
            if (selector.prerequisites.empty()) continue;
            const auto destination = puzzleSelectorCell({ component.screen, selector.id }, visibleOnly);
            if (!destination) continue;
            for (const auto& prerequisite : selector.prerequisites) {
                if (const auto source = puzzleSelectorCell(prerequisite, visibleOnly))
                    connections.push_back({ .source = *source, .destination = *destination });
            }
        }
    }
}

// Whether a selector waits for another, or for one that does.
bool MakerSession::dependsOnSelector(Puzzle::SelectorRef selector, Puzzle::SelectorRef prerequisite) const
{
    SelectorSet visited;
    std::vector pending { selector };
    while (!pending.empty()) {
        const auto candidate = pending.back();
        pending.pop_back();
        if (candidate == prerequisite) return true;
        if (!visited.insert(candidate).second) continue;
        if (const auto* entry = puzzleSelector(candidate))
            pending.insert(pending.end(), entry->prerequisites.begin(), entry->prerequisites.end());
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
        return refuse(MakerText::ChooseAPuzzleSelectorToComplete);
    }
    const Puzzle::SelectorRef clicked { screenCell(cell)->screen, selector->id };
    if (!selectedPuzzleSelectorSource_) {
        selectedPuzzleSelectorSource_ = clicked;
        status_ = tr(MakerText::ChooseThePuzzleSelectorToUnlock);
        return true;
    }
    const auto source = *selectedPuzzleSelectorSource_;
    if (source == clicked) return refuse(MakerText::ChooseADifferentPuzzleSelectorTo);

    auto definition = *overworldDefinition(clicked.screen);
    auto& prerequisites =
        findIn(definition.selectors, clicked.id, &Puzzle::PuzzleSelector::id)->prerequisites;
    const bool removed = std::erase(prerequisites, source) != 0;
    if (!removed) {
        if (dependsOnSelector(source, clicked)) return refuse(MakerText::ThatConnectionWouldCreateACycle);
        prerequisites.push_back(source);
    }
    editOverworldScreen(clicked.screen, std::move(definition));
    status_ = tr(removed ? MakerText::RemovedPuzzleSelectorConnection : MakerText::ConnectedPuzzleSelectors);
    return true;
}

// Lecterns.

const Puzzle::Lectern* MakerSession::lecternAt(GridPosition3 cell) const
{
    return overworld() ? overworldRecordAt(&Puzzle::Definition::lecterns, cell, true)
                       : editorParts::recordAt(editor_.lecterns(), cell);
}

bool MakerSession::editLectern(GridPosition3 cell, std::string text)
{
    endStroke();
    const auto address = screenCell(cell);
    if (overworld() && !address) return false;
    if (!address || address->screen == currentScreen_) {
        const auto index = editorParts::indexAt(editor_.lecterns(), cell);
        if (!index) return false;
        return editor_.lecterns()[*index].text == text ||
            finishEditorEdit(editor_.setLecternText(*index, std::move(text)));
    }
    auto definition = *overworldDefinition(address->screen);
    auto* lectern = editorParts::recordAt(definition.lecterns, address->local);
    if (!lectern) return false;
    if (lectern->text == text) return true;
    lectern->text = std::move(text);
    editOverworldScreen(address->screen, std::move(definition));
    status_ = tr(MakerText::UpdatedLecternText);
    return true;
}

} // namespace sokoban
