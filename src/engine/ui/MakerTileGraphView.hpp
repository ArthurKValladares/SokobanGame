#pragma once

#include "engine/MakerTileGraph.hpp"
#include "engine/ui/MakerView.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiScroll.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

struct MakerTileGraphAction {
    enum class Command : uint8_t { None, Close, Load };

    Command command = Command::None;
    // The id of the puzzle to load. Good until the graph is opened again.
    std::string_view puzzle;
};

// A campaign's tiles as a graph. A tile is drawn larger the more puzzles use
// it, and a line between two is thicker the more puzzles use both. Pointing at
// either names its puzzles; clicking lists them beside the graph, where one can
// be chosen and loaded.
class MakerTileGraphView {
public:
    // `unreadable` puzzles are left out of the graph, which then says so. What
    // was selected and filtered the last time stays, as far as it still can.
    void open(
        std::vector<MakerTileGraph::Puzzle> puzzles,
        std::size_t unreadable);
    // Lets go of the selected tile or line. False when there was none.
    [[nodiscard]] bool clearSelection();
    void setError(std::string_view error) { error_ = error; }

    [[nodiscard]] MakerTileGraphAction draw(
        UiContext& ui,
        Vec2 viewport,
        float scale,
        std::string_view campaign,
        const MakerViewInput& input);

    // Where a tile, or the middle of the line between two, was last drawn.
    // Nothing for one that is not.
    [[nodiscard]] std::optional<Vec2> drawnAt(TileType tile) const;
    [[nodiscard]] std::optional<Vec2> drawnAt(TileType a, TileType b) const;

private:
    // A tile, or two that are used together. `second` is Air for one.
    struct Subject {
        TileType first = TileType::Air;
        TileType second = TileType::Air;

        [[nodiscard]] bool pair() const { return second != TileType::Air; }
        [[nodiscard]] bool has(TileType tile) const
        {
            return tile == first || (pair() && tile == second);
        }
        bool operator==(const Subject&) const = default;
    };
    // What the places of the nodes were worked out for.
    struct Arrangement {
        Vec2 size;
        float scale = 0.0f;
        std::string_view language;

        bool operator==(const Arrangement&) const = default;
    };
    // Keeps the puzzles that have a tile, or those that do not.
    struct Filter {
        TileType tile = TileType::Air;
        bool without = false;
    };
    struct Layout;
    struct Row;
    struct Pane;

    void rebuild();
    void addFilter(TileType tile, bool without);
    [[nodiscard]] bool filteredBy(TileType tile) const;
    [[nodiscard]] bool showsKind(std::size_t kind) const
    {
        return (hiddenKinds_ & (1U << kind)) == 0;
    }
    void select(std::optional<Subject> subject);
    void arrange(UiContext& ui, UiRect canvas, float scale);
    [[nodiscard]] float radius(const MakerTileGraph::Node& node) const;
    [[nodiscard]] float thickness(const MakerTileGraph::Link& link) const;
    [[nodiscard]] std::span<const MakerTileGraph::Link> shownLinks() const;
    [[nodiscard]] const MakerTileGraph::Node* nodeFor(TileType tile) const;
    [[nodiscard]] Subject subjectOf(const MakerTileGraph::Link& link) const;
    [[nodiscard]] bool uses(
        const MakerTileGraph::Puzzle& puzzle,
        Subject subject) const;
    [[nodiscard]] std::size_t count(Subject subject) const;
    [[nodiscard]] std::string_view title(FrameArena& arena, Subject subject)
        const;
    [[nodiscard]] std::optional<Subject> subjectAt(Vec2 position) const;
    void drawGraph(
        UiContext& ui,
        const Layout& layout,
        std::optional<Subject> pointed,
        const MakerTileGraph::Puzzle* puzzle,
        const MakerViewInput& input) const;
    void drawTooltip(UiContext& ui, const Layout& layout, Subject subject)
        const;
    void drawPane(
        UiContext& ui,
        const UiInteraction& interaction,
        const Pane& pane,
        float scale,
        const MakerViewInput& input) const;

    std::vector<MakerTileGraph::Puzzle> allPuzzles_;
    // Those that the filters keep.
    std::vector<MakerTileGraph::Puzzle> puzzles_;
    std::vector<Filter> filters_;
    std::size_t unreadable_ = 0;
    std::string error_;
    MakerTileGraph graph_;
    // A bit for each makerView::TileKind. Basics are in nearly every puzzle, so
    // they would be linked to everything.
    uint32_t hiddenKinds_ = 1;
    // Lists of the tiles and the pairs take the place of the graph.
    bool listView_ = false;
    bool fewestFirst_ = false;
    // The list beside the graph has the puzzles, and not the tiles.
    bool sidePuzzles_ = false;
    // The fewest puzzles that a line is drawn for.
    uint32_t minimumShared_ = 1;

    std::optional<Subject> selected_;
    std::optional<std::size_t> selectedPuzzle_;
    UiControlId focus_ = 0;
    UiScroll scroll_;
    UiScroll tileScroll_;
    UiScroll pairScroll_;
    // The list of pairs has only those with this tile, unless it is Air.
    TileType pairsWith_ = TileType::Air;

    std::optional<Arrangement> arrangement_;
    UiRect canvas_;
};

} // namespace sokoban
