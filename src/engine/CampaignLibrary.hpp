#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class MakerDraftStore;
struct MakerRecoverySnapshot;
struct OverworldDraftOverride;

struct CampaignInfo {
    std::string id;
    std::string name;
    std::filesystem::path levelsRoot;
    bool bundled = false;
    // Changes when an existing numeric puzzle address is removed or reassigned.
    std::string progressKey;
};

[[nodiscard]] std::filesystem::path campaignProgressDirectory(
    const std::filesystem::path& saves, const CampaignInfo& info);

// A playable campaign is a complete numbered puzzle catalog and its overworld.
// The editable Maker documents are private to each campaign. Publishing
// installs an immutable playable revision so a failed save cannot damage the
// active one.
class CampaignLibrary {
public:
    static constexpr std::string_view defaultId = "default";
    static constexpr uint32_t defaultScreenWidth = 5;
    static constexpr uint32_t defaultScreenHeight = 3;
    CampaignLibrary(
        std::filesystem::path saveDirectory,
        std::filesystem::path bundledLevelsRoot);

    [[nodiscard]] std::vector<CampaignInfo> list() const;
    [[nodiscard]] CampaignInfo shipped() const;
    [[nodiscard]] bool hasLocalChanges(std::string_view id) const;
    // The shipped campaign reverts to its installed content and retains its
    // play slots. Removing a custom campaign also removes its play slots.
    void remove(std::string_view id) const;
    [[nodiscard]] bool usesShippedLevels(const CampaignInfo& campaign) const
    {
        return campaign.levelsRoot == bundled_;
    }
    [[nodiscard]] CampaignInfo get(std::string_view id) const;
    [[nodiscard]] CampaignInfo rename(std::string_view id, std::string_view name) const;
    [[nodiscard]] CampaignInfo create(
        std::string_view name,
        uint32_t screenWidth = defaultScreenWidth,
        uint32_t screenHeight = defaultScreenHeight) const;
    [[nodiscard]] CampaignInfo createFromDraft(
        std::string_view name,
        const MakerDraftStore& source,
        const OverworldDraftOverride& world,
        const MakerRecoverySnapshot* workingPuzzle = nullptr) const;
    // Returns a directory containing maker-drafts/ and the working level order.
    [[nodiscard]] std::filesystem::path openWorkspace(
        const CampaignInfo& campaign) const;
    [[nodiscard]] CampaignInfo publish(
        const CampaignInfo& campaign,
        std::string_view overworldName = "Overworld") const;

private:
    std::filesystem::path campaigns_;
    std::filesystem::path bundled_;
};

} // namespace sokoban
