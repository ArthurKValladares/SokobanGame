#pragma once

#include "engine/PuzzleProjectStore.hpp"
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
    [[nodiscard]] bool dirty() const;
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

    [[nodiscard]] std::vector<ScreenSummary> screens() const;
    [[nodiscard]] std::vector<OverworldScreenId> deletedScreens() const;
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
    [[nodiscard]] OverworldScreenId nextScreenId() const;
    [[nodiscard]] Puzzle::Definition defaultDefinition() const;
    void record(State before, std::string status);

    std::filesystem::path projectCampaignRoot_;
    std::optional<std::filesystem::path> runtimeCampaignRoot_;
    State state_;
    State savedState_;
    std::vector<State> undo_;
    std::vector<State> redo_;
    std::string status_;
    bool loaded_ = false;
    const MoodLibrary* moodLibrary_ = nullptr;
    uint64_t runtimePublicationRevision_ = 0;
};

} // namespace sokoban
