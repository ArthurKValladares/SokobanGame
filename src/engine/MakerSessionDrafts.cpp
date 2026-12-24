#include "engine/MakerSession.hpp"

#include "engine/EditorParts.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

// Starting, saving, loading and recovering drafts, and building the puzzle or
// overworld that they are played as.
namespace sokoban {
namespace {

bool validDraftSize(uint32_t width, uint32_t height)
{
    const auto valid = [](uint32_t length) {
        return length >= MakerSession::minDraftDimension && length <= MakerSession::maxDraftDimension;
    };
    return valid(width) && valid(height);
}

Puzzle::LayerRows emptyBoard(uint32_t width, uint32_t height)
{
    const int columns = static_cast<int>(width);
    const int rows = static_cast<int>(height);
    return { editorParts::emptyLayer(columns, rows, TileType::Ground), editorParts::emptyLayer(columns, rows) };
}

bool hasBoard(const Puzzle::Definition& definition)
{
    return !definition.layers.empty() && std::ranges::none_of(definition.layers, [](const auto& layer) {
        return layer.empty() || contains(layer, true, &std::string::empty);
    });
}

} // namespace

bool MakerSession::newDraft(uint32_t width, uint32_t height)
{
    if (overworld()) return newOverworldDraft(width, height);
    if (!validDraftSize(width, height)) {
        return refuse(trf(MakerText::BoardSizeLimits,
            { { "minimum", minDraftDimension }, { "maximum", maxDraftDimension } }));
    }
    replaceDraft({ .layers = emptyBoard(width, height) }, {});
    editor_.setActiveLayer(1);
    status_ = tr(MakerText::CreatedNewDraft);
    return true;
}

bool MakerSession::newOverworldDraft(uint32_t width, uint32_t height)
{
    if (!validDraftSize(width, height)) {
        return refuse(trf(MakerText::OverworldScreenSizeLimits,
            { { "minimum", minDraftDimension }, { "maximum", maxDraftDimension } }));
    }
    OverworldLayout layout {
        .screenWidth = width,
        .screenHeight = height,
        .screens = { { .id = 1, .file = overworldScreenFilename(1) } },
    };
    replaceOverworld({
        .layout = std::move(layout),
        .definitions = { { .screen = 1, .definition = { .layers = emptyBoard(width, height) } } },
    }, {});
    editor_.setActiveLayer(1);
    status_ = tr(MakerText::CreatedOverworldDraft);
    return true;
}

void MakerSession::startDraft(std::string name)
{
    draftName_ = std::move(name);
    draftId_.reset();
    unsavedChanges_ = needsSave_ = strokeChanged_ = false;
    ++editRevision_;
    clearSelection();
    clearTileInspection();
    clearLinkSelection();
    linkLayerIsolated_ = false;
    lastCell_.reset();
    visited_.clear();
    maskStrokeEnd_.reset();
}

void MakerSession::replaceDraft(Puzzle::Definition definition, std::string name)
{
    endStroke();
    editor_.loadDraft(std::move(definition));
    startDraft(std::move(name));
}

void MakerSession::replaceOverworld(OverworldDraftOverride draft, std::string name)
{
    OverworldMap::validateDraft(draft);
    OverworldState state { .layout = std::move(*draft.layout) };
    // Begin where the hero does.
    OverworldScreenId firstScreen = state.layout.screens.front().id;
    state.components.reserve(draft.definitions.size());
    for (auto& component : draft.definitions) {
        if (editorParts::containsPlayer(component.definition)) firstScreen = component.screen;
        component.definition.character = CharacterType::Lorekeeper;
        state.components.push_back(OverworldComponent::fromDraft(std::move(component)));
    }
    auto& archive = state.editArchive();
    archive.reserve(draft.archivedScreens.size());
    for (auto& component : draft.archivedScreens)
        archive.push_back(OverworldComponent::fromDraft(std::move(component)));

    endStroke();
    overworld_ = std::move(state);
    repositoryArchivedScreenIds_.clear();
    overworldUndo_.clear();
    overworldRedo_.clear();
    savedOverworldRevision_ = nextOverworldRevision_ = 0;
    currentScreen_ = firstScreen;
    editor_.setHistoryLimits({ .maxRecords = 0 });
    restoreCurrentOverworldScreen();
    startTool(Tool::Paint);
    editor_.setSelectedTile(TileType::Wall);
    startDraft(std::move(name));
}

// Named drafts.

MakerSession::SaveDraftResult MakerSession::saveDraft(const MakerDraftStore& store,
    std::string_view name, bool overwrite, const MoodLibrary* library)
{
    endStroke();
    try {
        draftName_ = overworld() ? saveOverworldDraft(store, name, overwrite, library)
                                 : savePuzzleDraft(store, name, overwrite, library);
        editor_.markDraftSaved(library);
        unsavedChanges_ = needsSave_ = false;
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

std::string MakerSession::saveOverworldDraft(const MakerDraftStore& store,
    std::string_view name, bool overwrite, const MoodLibrary* library)
{
    auto draft = overworldDraft();
    for (auto& component : draft.definitions) refreshBoardMood(component.definition.lighting, library);
    store.saveOverworld(name, draft, overwrite);
    // The screens whose lighting followed the library take the saved copy. The
    // others keep the definitions that they share with the history.
    for (auto& saved : draft.definitions) {
        auto& component = *findIn(overworld_->components, saved.screen, &OverworldComponent::screen);
        if (saved.definition.lighting != component.definition->lighting)
            component.replace(std::move(saved.definition));
    }
    savedOverworldRevision_ = overworld_->revision;
    return std::string(name);
}

std::string MakerSession::savePuzzleDraft(const MakerDraftStore& store,
    std::string_view name, bool overwrite, const MoodLibrary* library)
{
    // Saving is when a puzzle's islands are placed.
    auto definition = editor_.bakedDocumentDefinition();
    refreshBoardMood(definition.lighting, library);
    auto saved = overwrite && draftId_ && name == draftName_
        ? store.saveById(*draftId_, definition)
        : store.save(name, definition, overwrite);
    draftId_ = std::move(saved.id);
    return std::move(saved.name);
}

bool MakerSession::loadDraft(const MakerDraftStore& store,
    std::string_view name, std::optional<std::string_view> puzzleId)
{
    try {
        if (overworld()) {
            replaceOverworld(store.loadOverworld(name), std::string(name));
        } else {
            auto saved = puzzleId ? store.findPuzzleById(*puzzleId) : store.findPuzzleByName(name);
            if (!saved) return refuse("This draft is no longer available.");
            replaceDraft(store.loadById(saved->id), std::move(saved->name));
            draftId_ = std::move(saved->id);
        }
        status_ = tr(MakerText::LoadedDraft);
        return true;
    } catch (const std::exception& error) {
        return refuse(error.what());
    }
}

void MakerSession::updateSavedDraftName(std::string_view id, std::string name)
{
    if (draftId_ != id || draftName_ == name) return;
    draftName_ = std::move(name);
    ++editRevision_;
}

void MakerSession::updateSavedOverworldName(std::string_view previousName, std::string name)
{
    if (!overworld() || draftName_ != previousName || draftName_ == name) return;
    draftName_ = std::move(name);
    ++editRevision_;
}

void MakerSession::detachDeletedDraft(std::string_view name, const std::optional<std::string>& id)
{
    // Puzzles are saved with an id, and overworlds by their name only.
    const bool matches = overworld() ? !id && draftName_ == name
        : id && (draftId_ ? draftId_ == id : draftName_ == name);
    if (!matches || draftName_.empty()) return;
    endStroke();
    draftId_.reset();
    draftName_.clear();
    needsSave_ = true;
    ++editRevision_;
    status_ = tr(MakerText::SavedDraftDeletedThisBoardIs);
}

// Autosaves.

MakerRecoverySnapshot MakerSession::recoverySnapshot() const
{
    if (overworld()) return { draftName_, std::nullopt, currentScreen_, overworldDraft() };
    return { draftName_, draftId_, std::nullopt, editor_.documentDefinition() };
}

bool MakerSession::restoreRecovery(MakerRecoverySnapshot snapshot)
{
    // A session restores only the kind of document it already edits. The Maker
    // keeps one session for puzzles and one for the overworld, and gives each
    // autosave to the matching one.
    auto* world = std::get_if<OverworldDraftOverride>(&snapshot.document);
    if ((world != nullptr) != overworld()) {
        return refuse(overworld() ? MakerText::OpenPuzzleMakerToRecoverThis
                                  : MakerText::OpenOverworldMakerToRecoverThis);
    }
    try {
        if (world) {
            replaceOverworld(std::move(*world), std::move(snapshot.draftName));
            if (snapshot.activeScreen) selectOverworldScreen(*snapshot.activeScreen);
        } else {
            auto& definition = std::get<Puzzle::Definition>(snapshot.document);
            if (!hasBoard(definition)) return refuse("The autosave has no board.");
            replaceDraft(std::move(definition), std::move(snapshot.draftName));
            draftId_ = std::move(snapshot.draftId);
        }
        needsSave_ = true;
        status_ = tr(MakerText::RecoveredAutosavedEdits);
        return true;
    } catch (const std::exception& error) {
        return refuse(error.what());
    }
}

// Test play.

std::optional<Puzzle> MakerSession::buildPlaytestPuzzle(Puzzle::Definition* testedDefinition)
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
        auto puzzle = Puzzle::loadFromDefinition(definition, "puzzle editor draft");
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

} // namespace sokoban
