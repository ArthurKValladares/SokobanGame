#pragma once

#include "engine/OverworldMap.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sokoban {

// Headless project-level editor for the composed overworld. It deliberately
// owns topology rather than tile editing; PuzzleEditor remains the authority
// for one component definition at a time.
class OverworldMapEditor {
public:
    struct ScreenSummary {
        OverworldScreenId id = 0;
        OverworldSlot slot {};
        std::filesystem::path path;
        std::size_t selectorCount = 0;
        bool selected = false;
    };

    void initialize(
        const std::filesystem::path& projectCampaignRoot,
        std::optional<std::filesystem::path> runtimeCampaignRoot = std::nullopt);
    [[nodiscard]] bool reload();
    void setMoodLibrary(const MoodLibrary* library) { moodLibrary_ = library; }

    [[nodiscard]] bool loaded() const { return loaded_; }
    [[nodiscard]] bool dirty() const { return dirty_; }
    [[nodiscard]] bool canUndo() const { return !undo_.empty(); }
    [[nodiscard]] bool canRedo() const { return !redo_.empty(); }
    [[nodiscard]] const OverworldLayout& layout() const { return state_.layout; }
    [[nodiscard]] std::optional<OverworldScreenId> selectedScreen() const
    {
        return state_.selected;
    }
    [[nodiscard]] const std::string& status() const { return status_; }
    [[nodiscard]] const std::filesystem::path& projectCampaignRoot() const
    {
        return projectCampaignRoot_;
    }

    // Both by number, and kept for the window that lists them every frame.
    [[nodiscard]] const std::vector<ScreenSummary>& screens() const { return screens_; }
    // As of the last reload() or save().
    [[nodiscard]] const std::vector<OverworldScreenId>& deletedScreens() const { return deletedScreens_; }
    [[nodiscard]] const OverworldScreenSpec* screen(
        OverworldScreenId id) const;
    [[nodiscard]] const Puzzle::Definition* definition(
        OverworldScreenId id) const;
    // Keep externally persisted component mask migrations across topology
    // undo/redo. A missing before splat represents the implicit legacy splat.
    bool remapGroundSplatMask(
        OverworldScreenId id,
        const std::optional<Puzzle::GroundSplat>& before,
        const Puzzle::GroundSplat& after);
    [[nodiscard]] std::filesystem::path screenPath(
        OverworldScreenId id) const;
    [[nodiscard]] OverworldDraftOverride draftOverride(
        std::optional<OverworldDefinitionOverride> activeDefinition =
            std::nullopt) const;

    [[nodiscard]] bool addAdjacentScreen(
        OverworldScreenId source,
        OverworldSlot slot);

    [[nodiscard]] bool selectScreen(OverworldScreenId id);
    [[nodiscard]] bool addScreen(OverworldSlot slot);
    [[nodiscard]] bool moveScreen(OverworldScreenId id, OverworldSlot slot);
    [[nodiscard]] bool deleteScreen(OverworldScreenId id);
    [[nodiscard]] bool restoreDeletedScreen(
        OverworldScreenId id,
        OverworldSlot slot);
    [[nodiscard]] bool undo();
    [[nodiscard]] bool redo();
    [[nodiscard]] bool save();
    [[nodiscard]] uint64_t runtimePublicationRevision() const { return runtimePublicationRevision_; }

private:
    struct DraftScreen {
        OverworldScreenSpec spec;
        Puzzle::Definition definition;

        [[nodiscard]] OverworldScreenId id() const { return spec.id; }
        bool operator==(const DraftScreen&) const = default;
    };

    struct State {
        OverworldLayout layout;
        std::vector<DraftScreen> screens;
        std::optional<OverworldScreenId> selected;
        std::vector<OverworldScreenId> retiredIds;
        std::vector<OverworldScreenId> restoredIds;

        bool operator==(const State&) const = default;
    };

    [[nodiscard]] DraftScreen* draftScreen(OverworldScreenId id);
    [[nodiscard]] const DraftScreen* draftScreen(OverworldScreenId id) const;
    [[nodiscard]] bool slotAvailable(
        OverworldSlot slot,
        std::optional<OverworldScreenId> ignore = std::nullopt) const;
    [[nodiscard]] std::vector<OverworldScreenId> readDeletedScreens() const;
    [[nodiscard]] OverworldScreenId nextScreenId() const;
    [[nodiscard]] Puzzle::Definition defaultDefinition() const;
    // Adds a screen to the draft and selects it.
    void placeScreen(OverworldScreenId id, OverworldSlot slot, Puzzle::Definition definition);
    void record(State before, std::string status);
    // Works out what is answered every frame, after a change to `state_`.
    void stateChanged();
    // One step from one history to the other.
    bool step(std::vector<State>& from, std::vector<State>& to);

    std::filesystem::path projectCampaignRoot_;
    std::optional<std::filesystem::path> runtimeCampaignRoot_;
    State state_;
    State savedState_;
    std::vector<ScreenSummary> screens_;
    std::vector<OverworldScreenId> deletedScreens_;
    std::vector<State> undo_;
    std::vector<State> redo_;
    std::string status_;
    bool loaded_ = false;
    bool dirty_ = false;
    const MoodLibrary* moodLibrary_ = nullptr;
    uint64_t runtimePublicationRevision_ = 0;
};

} // namespace sokoban
