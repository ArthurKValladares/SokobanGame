#include "engine/OverworldMapEditor.hpp"

#include "engine/EditorParts.hpp"
#include "engine/Lookup.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/PathText.hpp"
#include "engine/Paths.hpp"
#include "engine/PuzzleProjectStore.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace sokoban {
void OverworldMapEditor::initialize(
    const std::filesystem::path& projectCampaignRoot,
    std::optional<std::filesystem::path> runtimeCampaignRoot)
{
    projectCampaignRoot_ = normalizedPath(projectCampaignRoot);
    runtimeCampaignRoot_ = std::move(runtimeCampaignRoot);
    if (runtimeCampaignRoot_) runtimeCampaignRoot_ = normalizedPath(*runtimeCampaignRoot_);
    (void)reload();
}

bool OverworldMapEditor::reload()
{
    loaded_ = false;
    state_ = {};
    savedState_ = {};
    undo_.clear();
    redo_.clear();
    try {
        State loaded;
        const std::filesystem::path root = projectCampaignRoot_ / "overworld";
        loaded.layout = loadOverworldLayout(root / "layout.json");
        loaded.screens.reserve(loaded.layout.screens.size());
        for (const OverworldScreenSpec& spec : loaded.layout.screens) {
            loaded.screens.push_back({
                .spec = spec,
                .definition = Puzzle::loadDefinitionFromFile(root / spec.file),
            });
        }
        loaded.selected = loaded.layout.screens.front().id;
        for (const DraftScreen& screen : loaded.screens) {
            if (!editorParts::containsPlayer(screen.definition)) continue;
            loaded.selected = screen.spec.id;
            break;
        }
        state_ = std::move(loaded);
        savedState_ = state_;
        loaded_ = true;
        status_ = "Loaded composed overworld layout.";
    } catch (const std::exception& error) {
        status_ = error.what();
    }
    deletedScreens_ = readDeletedScreens();
    stateChanged();
    return loaded_;
}

void OverworldMapEditor::stateChanged()
{
    dirty_ = state_.layout != savedState_.layout ||
        state_.screens != savedState_.screens ||
        state_.retiredIds != savedState_.retiredIds ||
        state_.restoredIds != savedState_.restoredIds;
    screens_.clear();
    for (const DraftScreen& screen : state_.screens) {
        screens_.push_back({
            .id = screen.spec.id,
            .slot = screen.spec.slot,
            .path = projectCampaignRoot_ / "overworld" / screen.spec.file,
            .selectorCount = screen.definition.selectors.size(),
            .selected = state_.selected == screen.spec.id,
        });
    }
    std::ranges::sort(screens_, {}, &ScreenSummary::id);
}

std::vector<OverworldScreenId> OverworldMapEditor::readDeletedScreens() const
{
    std::vector<OverworldScreenId> result;
    std::error_code error;
    const std::filesystem::path root =
        projectCampaignRoot_ / "overworld/Deleted";
    if (!std::filesystem::is_directory(root, error)) {
        return result;
    }
    for (const std::filesystem::directory_entry& entry :
         std::filesystem::directory_iterator(root, error)) {
        if (!entry.is_regular_file(error)) continue;
        if (const auto id = overworldScreenIdFromFilename(entry.path())) result.push_back(*id);
    }
    std::ranges::sort(result);
    return result;
}

const OverworldScreenSpec* OverworldMapEditor::screen(
    OverworldScreenId id) const
{
    const DraftScreen* found = draftScreen(id);
    return found ? &found->spec : nullptr;
}

const Puzzle::Definition* OverworldMapEditor::definition(
    OverworldScreenId id) const
{
    const DraftScreen* found = draftScreen(id);
    return found ? &found->definition : nullptr;
}

bool OverworldMapEditor::remapGroundSplatMask(
    OverworldScreenId id,
    const std::optional<Puzzle::GroundSplat>& before,
    const Puzzle::GroundSplat& after)
{
    bool changed = false;
    const auto remapState = [&](State& state) {
        auto* screen = findIn(state.screens, id, &DraftScreen::id);
        if (screen && editorParts::remapGroundSplat(screen->definition.groundSplats, before, after)) changed = true;
    };
    remapState(state_);
    remapState(savedState_);
    std::ranges::for_each(undo_, remapState);
    std::ranges::for_each(redo_, remapState);
    if (changed) stateChanged();
    return changed;
}

std::filesystem::path OverworldMapEditor::screenPath(
    OverworldScreenId id) const
{
    const OverworldScreenSpec* found = screen(id);
    return found
        ? projectCampaignRoot_ / "overworld" / found->file
        : std::filesystem::path {};
}

OverworldDraftOverride OverworldMapEditor::draftOverride(
    std::optional<OverworldDefinitionOverride> activeDefinition) const
{
    OverworldDraftOverride result;
    result.layout = state_.layout;
    result.definitions.reserve(state_.screens.size());
    for (const DraftScreen& screen : state_.screens) {
        const bool active = activeDefinition &&
            activeDefinition->screen == screen.spec.id;
        const bool hasProjectFile = std::filesystem::is_regular_file(
            projectCampaignRoot_ / "overworld" / screen.spec.file);
        // Existing component files are deliberately left file-backed. They
        // may have been saved by PuzzleEditor after this topology draft was
        // opened, and its latest work must win over our loaded snapshot.
        if (active || !hasProjectFile) {
            result.definitions.push_back({
                .screen = screen.spec.id,
                .definition = active
                    ? activeDefinition->definition
                    : screen.definition,
            });
        }
    }
    if (activeDefinition && !draftScreen(activeDefinition->screen)) {
        throw std::runtime_error(
            "active overworld component is absent from the topology draft");
    }
    return result;
}

bool OverworldMapEditor::addAdjacentScreen(
    OverworldScreenId source,
    OverworldSlot slot)
{
    const OverworldScreenSpec* sourceSpec = screen(source);
    if (!sourceSpec || !slotAvailable(slot)) {
        status_ = "Choose an empty cardinal slot beside an existing screen.";
        return false;
    }
    if (!slotsShareEdge(slot, sourceSpec->slot)) {
        status_ = "New screens must be placed directly north, east, south, or west.";
        return false;
    }
    if (!addScreen(slot)) {
        return false;
    }
    status_ = "Added adjacent ground screen " +
        std::to_string(*state_.selected) + ".";
    return true;
}

bool OverworldMapEditor::selectScreen(OverworldScreenId id)
{
    if (!screen(id)) {
        status_ = "Cannot select a missing overworld screen.";
        return false;
    }
    state_.selected = id;
    stateChanged();
    status_ = "Selected overworld screen " + std::to_string(id) + ".";
    return true;
}

bool OverworldMapEditor::addScreen(OverworldSlot slot)
{
    if (!loaded_ || !slotAvailable(slot)) {
        status_ = "The requested overworld slot is already occupied.";
        return false;
    }
    State before = state_;
    const OverworldScreenId id = nextScreenId();
    placeScreen(id, slot, defaultDefinition());
    record(std::move(before),
        "Added screen " + std::to_string(id) +
        " to the draft.");
    return true;
}

void OverworldMapEditor::placeScreen(OverworldScreenId id, OverworldSlot slot, Puzzle::Definition definition)
{
    const OverworldScreenSpec spec { .id = id, .file = overworldScreenFilename(id), .slot = slot };
    state_.layout.screens.push_back(spec);
    state_.screens.push_back({ spec, std::move(definition) });
    state_.selected = id;
}

bool OverworldMapEditor::moveScreen(
    OverworldScreenId id,
    OverworldSlot slot)
{
    DraftScreen* target = draftScreen(id);
    if (!target || !slotAvailable(slot, id)) {
        status_ = "The requested overworld slot is unavailable.";
        return false;
    }
    State before = state_;
    target->spec.slot = slot;
    if (auto* spec = findIn(state_.layout.screens, id, &OverworldScreenSpec::id)) spec->slot = slot;
    record(std::move(before), "Moved overworld screen " + std::to_string(id) + ".");
    return true;
}

bool OverworldMapEditor::deleteScreen(OverworldScreenId id)
{
    if (state_.screens.size() <= 1) {
        status_ = "An overworld must contain at least one screen.";
        return false;
    }
    if (!draftScreen(id)) {
        status_ = "Cannot delete a missing overworld screen.";
        return false;
    }
    State before = state_;
    std::erase_if(state_.layout.screens,
        [id](const OverworldScreenSpec& spec) { return spec.id == id; });
    std::erase_if(state_.screens,
        [id](const DraftScreen& screen) { return screen.id() == id; });
    if (std::erase(state_.restoredIds, id) == 0 && contains(savedState_.screens, id, &DraftScreen::id)) {
        state_.retiredIds.push_back(id);
    }
    state_.selected = state_.screens.front().id();
    record(std::move(before),
        "Removed screen " + std::to_string(id) +
        " from the draft; saving moves its file to Deleted.");
    return true;
}

bool OverworldMapEditor::restoreDeletedScreen(
    OverworldScreenId id,
    OverworldSlot slot)
{
    if (!loaded_ || screen(id) || !slotAvailable(slot)) {
        status_ = "The deleted screen ID or requested slot is unavailable.";
        return false;
    }
    const std::filesystem::path deletedPath = projectCampaignRoot_ /
        "overworld/Deleted" / overworldScreenFilename(id);
    try {
        Puzzle::Definition restored = Puzzle::loadDefinitionFromFile(deletedPath);
        State before = state_;
        placeScreen(id, slot, std::move(restored));
        state_.restoredIds.push_back(id);
        record(std::move(before),
            "Restored screen " + std::to_string(id) +
            " to the draft.");
        return true;
    } catch (const std::exception& error) {
        status_ = error.what();
        return false;
    }
}

bool OverworldMapEditor::undo()
{
    status_ = canUndo() ? "Undid topology edit." : "No topology edit to undo.";
    return step(undo_, redo_);
}

bool OverworldMapEditor::redo()
{
    status_ = canRedo() ? "Redid topology edit." : "No topology edit to redo.";
    return step(redo_, undo_);
}

bool OverworldMapEditor::step(std::vector<State>& from, std::vector<State>& to)
{
    if (from.empty()) return false;
    to.push_back(std::exchange(state_, std::move(from.back())));
    from.pop_back();
    stateChanged();
    return true;
}

bool OverworldMapEditor::save()
{
    if (!loaded_) {
        status_ = "No composed overworld is loaded.";
        return false;
    }
    const State draft = state_;
    const PuzzleProjectStore::Result result = PuzzleProjectStore::transact(
        projectCampaignRoot_,
        runtimeCampaignRoot_,
        [&draft, library = moodLibrary_](const std::filesystem::path& root) {
            const std::filesystem::path overworldRoot = root / "overworld";
            const std::filesystem::path deletedRoot = overworldRoot / "Deleted";
            std::filesystem::create_directories(overworldRoot);

            for (OverworldScreenId id : draft.retiredIds) {
                const std::filesystem::path source = overworldRoot / overworldScreenFilename(id);
                if (!std::filesystem::exists(source)) continue;
                std::filesystem::create_directories(deletedRoot);
                const std::filesystem::path destination = deletedRoot / source.filename();
                if (std::filesystem::exists(destination)) {
                    throw std::runtime_error(
                        "deleted overworld screen already exists: " + pathText(destination));
                }
                std::filesystem::rename(source, destination);
            }
            for (OverworldScreenId id : draft.restoredIds) {
                std::error_code error;
                std::filesystem::remove(deletedRoot / overworldScreenFilename(id), error);
                if (error) {
                    throw std::runtime_error(
                        "cannot retire restored overworld file: " +
                        error.message());
                }
            }
            for (const DraftScreen& screen : draft.screens) {
                const std::filesystem::path activePath =
                    overworldRoot / screen.spec.file;
                // Existing components may have newer tile edits in the staged project.
                const bool existing = std::filesystem::is_regular_file(activePath);
                if (existing && (!library || library->entries().empty())) continue;
                auto definition = existing ? Puzzle::loadDefinitionFromFile(activePath) : screen.definition;
                if (refreshBoardMood(definition.lighting, library) || !existing) {
                    editorParts::writeBoard(activePath, definition);
                }
            }
            writeOverworldLayout(
                overworldRoot / "layout.json", draft.layout);
        });
    if (!result.succeeded) {
        status_ = result.originalsPreserved
            ? "Overworld save rejected; original files were preserved: " +
                result.message
            : "Overworld save failed and rollback was incomplete: " +
                result.message;
        return false;
    }

    if (runtimeCampaignRoot_) {
        ++runtimePublicationRevision_;
    }
    const std::optional<OverworldScreenId> selected = state_.selected;
    if (!reload()) {
        return false;
    }
    if (selected && screen(*selected)) {
        state_.selected = selected;
        savedState_.selected = selected;
        stateChanged();
    }
    status_ = "Saved and validated the complete overworld project.";
    return true;
}

OverworldMapEditor::DraftScreen* OverworldMapEditor::draftScreen(
    OverworldScreenId id)
{
    return findIn(state_.screens, id, &DraftScreen::id);
}

const OverworldMapEditor::DraftScreen* OverworldMapEditor::draftScreen(
    OverworldScreenId id) const
{
    return findIn(state_.screens, id, &DraftScreen::id);
}

bool OverworldMapEditor::slotAvailable(
    OverworldSlot slot,
    std::optional<OverworldScreenId> ignore) const
{
    return std::ranges::none_of(
        state_.screens,
        [&](const DraftScreen& screen) {
            return screen.spec.slot == slot && screen.spec.id != ignore;
        });
}

OverworldScreenId OverworldMapEditor::nextScreenId() const
{
    OverworldScreenId maximum = 0;
    for (const DraftScreen& screen : state_.screens) {
        maximum = std::max(maximum, screen.spec.id);
    }
    for (OverworldScreenId id : readDeletedScreens()) {
        maximum = std::max(maximum, id);
    }
    if (maximum == std::numeric_limits<OverworldScreenId>::max()) {
        throw std::runtime_error("overworld screen ID space is exhausted");
    }
    return maximum + 1;
}

Puzzle::Definition OverworldMapEditor::defaultDefinition() const
{
    const int width = static_cast<int>(state_.layout.screenWidth);
    const int height = static_cast<int>(state_.layout.screenHeight);
    Puzzle::Definition definition;
    std::size_t depth = 2;
    if (!state_.screens.empty()) {
        const Puzzle::Definition& first = state_.screens.front().definition;
        depth = std::max(depth, first.layers.size());
        definition.waterLayer = first.waterLayer;
    }
    definition.layers.assign(depth, editorParts::emptyLayer(width, height));
    definition.layers.front() = editorParts::emptyLayer(width, height, TileType::Ground);
    return definition;
}

void OverworldMapEditor::record(State before, std::string status)
{
    undo_.push_back(std::move(before));
    redo_.clear();
    stateChanged();
    status_ = std::move(status);
}

} // namespace sokoban
