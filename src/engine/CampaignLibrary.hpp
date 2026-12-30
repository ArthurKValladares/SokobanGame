#pragma once

#include "engine/MakerDraftStore.hpp"
#include "engine/PuzzleCatalog.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

struct OverworldDraftOverride;

struct CampaignInfo {
    std::string id;
    std::string name;
    std::filesystem::path contentRoot;
    bool bundled = false;
    // Keeps existing play slots associated with their published campaign.
    std::string progressKey;
};

[[nodiscard]] std::filesystem::path campaignProgressDirectory(
    const std::filesystem::path& saves, const CampaignInfo& info);

// A playable campaign is a catalog of independent puzzles and its overworld.
// Overworld selectors reference shared drafts. Publishing gives each linked
// puzzle a stable ID in an immutable playable revision.
class CampaignLibrary {
public:
    static constexpr std::string_view defaultId = "default";
    static constexpr uint32_t defaultScreenWidth = 5;
    static constexpr uint32_t defaultScreenHeight = 3;
    CampaignLibrary(
        const std::filesystem::path& saveDirectory,
        std::filesystem::path bundledContentRoot);

    [[nodiscard]] std::vector<CampaignInfo> list() const;
    [[nodiscard]] CampaignInfo shipped() const;
    [[nodiscard]] bool hasLocalChanges(std::string_view id) const;
    // The shipped campaign reverts to its installed content and retains its
    // play slots. Removing a custom campaign also removes its play slots.
    void remove(std::string_view id) const;
    [[nodiscard]] bool usesShippedPuzzles(const CampaignInfo& campaign) const
    {
        return campaign.contentRoot == bundled_;
    }
    [[nodiscard]] CampaignInfo get(std::string_view id) const;
    [[nodiscard]] CampaignInfo rename(std::string_view id, std::string_view name) const;
    [[nodiscard]] CampaignInfo create(
        std::string_view name,
        uint32_t screenWidth = defaultScreenWidth,
        uint32_t screenHeight = defaultScreenHeight) const;
    [[nodiscard]] CampaignInfo createFromDraft(
        std::string_view name,
        const OverworldDraftOverride& world) const;
    // Make shipped puzzles and previously campaign-local saved drafts available in Maker.
    void preparePuzzleLibrary() const;
    [[nodiscard]] std::vector<std::string> defaultPuzzleIds() const;
    // The number that each puzzle of the default campaign has, by its saved ID.
    // puzzle60.scr is number 60, whatever its name.
    [[nodiscard]] std::map<std::string, PuzzleId, std::less<>> defaultPuzzleNumbers() const;
    // Unique puzzle IDs linked from the campaign's saved working overworld.
    [[nodiscard]] std::vector<std::string> puzzleIds(const CampaignInfo& campaign) const;
    // Returns the working overworld and recovery directory.
    [[nodiscard]] std::filesystem::path openWorkspace(
        const CampaignInfo& campaign) const;
    [[nodiscard]] std::vector<OverworldScreenId> archivedOverworldScreenIds(
        const std::filesystem::path& sourceRoot) const;
    [[nodiscard]] OverworldDefinitionOverride loadArchivedOverworldScreen(
        const std::filesystem::path& sourceRoot, OverworldScreenId id) const;
    [[nodiscard]] CampaignInfo publish(
        const CampaignInfo& campaign,
        std::string_view overworldName = "Overworld") const;

    [[nodiscard]] std::vector<PuzzleCatalog::Entry> archivedPuzzles(
        const std::filesystem::path& sourceRoot) const;
    // Make a repository archive available as a shared draft. Publishing its
    // selector in the official campaign restores the original gameplay ID.
    [[nodiscard]] MakerDraftStore::SavedPuzzle restoreArchivedPuzzle(
        const std::filesystem::path& sourceRoot, PuzzleId id) const;
    void purgeArchivedPuzzle(const std::filesystem::path& sourceRoot, PuzzleId id) const;

    // Developer publication of saved official drafts to the repository.
    // Conflicting edits fail before any file is replaced.
    void publishToSource(const CampaignInfo& campaign,
        const std::filesystem::path& sourceRoot,
        const std::optional<std::filesystem::path>& runtimeRoot = std::nullopt,
        std::string_view overworldName = "Overworld") const;

private:
    std::filesystem::path campaigns_;
    std::filesystem::path bundled_;
};

} // namespace sokoban
