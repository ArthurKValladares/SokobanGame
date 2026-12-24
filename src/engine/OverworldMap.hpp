#pragma once

#include "engine/Puzzle.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

using OverworldScreenId = uint32_t;

struct OverworldSlot {
    int x = 0;
    int y = 0;

    bool operator==(const OverworldSlot&) const = default;
};

// How many screens `to` lies east and south of `from`.
[[nodiscard]] constexpr GridPosition operator-(OverworldSlot to, OverworldSlot from)
{
    return { to.x - from.x, to.y - from.y };
}

// Whether two screens lie side by side.
[[nodiscard]] inline bool slotsShareEdge(OverworldSlot a, OverworldSlot b)
{
    return gridDistance(a - b, {}) == 1;
}

// Whether two screens meet at an edge or a corner. A screen meets itself.
[[nodiscard]] inline bool slotsMeet(OverworldSlot a, OverworldSlot b)
{
    const GridPosition apart = a - b;
    return std::abs(apart.x) <= 1 && std::abs(apart.y) <= 1;
}

struct OverworldScreenSpec {
    OverworldScreenId id = 0;
    std::filesystem::path file;
    OverworldSlot slot {};

    bool operator==(const OverworldScreenSpec&) const = default;
};

struct OverworldLayout {
    static constexpr uint32_t maxScreenDimension = 256;
    static constexpr int64_t maxSlotSpan = 128;
    static constexpr uint64_t maxComposedCells = 16ULL * 1024ULL * 1024ULL;

    int format = 3;
    uint32_t screenWidth = 0;
    uint32_t screenHeight = 0;
    std::vector<OverworldScreenSpec> screens;
    bool operator==(const OverworldLayout&) const = default;

    // Where a screen's first cell lies on a board whose own first cell is that
    // of the screen in slot `from`.
    [[nodiscard]] GridPosition screenOrigin(OverworldSlot slot, OverworldSlot from) const
    {
        const GridPosition screensAway = slot - from;
        return { screensAway.x * static_cast<int>(screenWidth), screensAway.y * static_cast<int>(screenHeight) };
    }
};

// Strict, versioned layout I/O. The path names layout.json itself rather than
// its parent directory so project transactions can stage or inspect one file.
[[nodiscard]] OverworldLayout loadOverworldLayout(
    const std::filesystem::path& path);
[[nodiscard]] std::string overworldScreenFilename(OverworldScreenId id);
[[nodiscard]] std::optional<OverworldScreenId> overworldScreenIdFromFilename(
    const std::filesystem::path& path);
void writeOverworldLayout(
    const std::filesystem::path& path,
    const OverworldLayout& layout);

enum class OverworldValidationMode : uint8_t {
    // Allows unassigned selectors and incomplete puzzle coverage while
    // authors build the map. Every assigned target must still exist.
    Structural,
    // Playable/shipping content: unassigned selectors remain inert so authors
    // can repair orphaned flags in the editor. Every puzzle must still
    // be reachable through a selector. Flags can share targets across the overworld.
    Production,
};

struct OverworldScreenRuntime {
    OverworldScreenId id = 0;
    std::filesystem::path file;
    OverworldSlot slot {};
    GridPosition origin {};
    uint32_t depth = 0;
    Puzzle::Definition definition;
};

struct OverworldSelectorRuntime {
    OverworldScreenId screen = 0;
    uint32_t localId = 0;
    uint32_t runtimeId = 0;
    GridPosition3 globalCell {};
    std::optional<PuzzleId> target;
    std::optional<std::string> draftName;
    std::optional<std::string> draftId;
    std::vector<uint32_t> prerequisites;
};

struct OverworldDefinitionOverride {
    OverworldScreenId screen = 0;
    Puzzle::Definition definition;
    // Identifies the repository archive this screen was imported from, even
    // after restoring and editing its contents in Maker.
    std::optional<std::string> sourceFingerprint = std::nullopt;
};

// An editor draft may replace the topology as well as any number of component
// definitions. A missing layout keeps the file-backed layout, which is useful
// when only one actively edited component is unsaved.
struct OverworldDraftOverride {
    std::optional<OverworldLayout> layout;
    std::vector<OverworldDefinitionOverride> definitions;
    // Maker retains removed components outside the playable layout.
    std::vector<OverworldDefinitionOverride> archivedScreens {};
};

// Separately authored overworld chunks composed into one ordinary Puzzle.
// Gameplay can therefore cross a walkable physical seam without resetting Rules,
// GameplaySession, presentation history, or the undo chain.
class OverworldMap {
public:
    // Complete authoring drafts are valid while the player start is absent.
    static void validateDraft(const OverworldDraftOverride& draft);

    [[nodiscard]] static OverworldMap load(
        const std::filesystem::path& overworldRoot,
        std::optional<OverworldDraftOverride> draftOverride =
            std::nullopt);

    [[nodiscard]] const OverworldLayout& layout() const { return layout_; }
    [[nodiscard]] const Puzzle& board() const { return board_; }
    [[nodiscard]] uint64_t fingerprint() const { return fingerprint_; }
    [[nodiscard]] GridPosition normalizationOffset() const
    {
        return normalizationOffset_;
    }
    [[nodiscard]] OverworldScreenId startScreen() const
    {
        return startScreen_;
    }
    [[nodiscard]] const std::vector<OverworldScreenRuntime>& screens() const
    {
        return screens_;
    }
    [[nodiscard]] const std::vector<OverworldSelectorRuntime>& selectors() const
    {
        return selectors_;
    }

    [[nodiscard]] const OverworldScreenRuntime* screen(
        OverworldScreenId id) const;
    [[nodiscard]] std::optional<OverworldScreenId> screenAt(
        GridPosition3 globalCell) const;
    [[nodiscard]] std::optional<GridPosition3> toGlobal(
        OverworldScreenId screenId,
        GridPosition3 localCell) const;
    [[nodiscard]] std::optional<GridPosition3> toLocal(
        OverworldScreenId screenId,
        GridPosition3 globalCell) const;
    [[nodiscard]] std::vector<OverworldScreenId> visibleNeighborhood(
        OverworldScreenId activeScreen) const;

    // Catalog-dependent selector checks live here so the content pipeline,
    // project store, and campaign setup can share the same target validation.
    void validatePuzzleSelectors(
        std::span<const PuzzleId> puzzles,
        OverworldValidationMode mode) const;

private:
    // What measuring the slot bounding box tells the rest of load().
    struct SlotExtent {
        GridPosition minimum {};
        int64_t spanX = 0;
        int64_t spanY = 0;
    };

    // Stages of the load() factory. Static and taking the map because they run
    // while it is still being built.
    static SlotExtent validateSlotSpanAndNormalize(OverworldMap& map);
    static void composeScreenGrid(
        OverworldMap& map, Puzzle::Definition& composed, uint32_t maximumDepth);

    OverworldLayout layout_;
    Puzzle board_;
    GridPosition normalizationOffset_ {};
    uint64_t fingerprint_ = 0;
    OverworldScreenId startScreen_ = 0;
    std::vector<OverworldScreenRuntime> screens_;
    std::vector<OverworldSelectorRuntime> selectors_;
};

} // namespace sokoban
