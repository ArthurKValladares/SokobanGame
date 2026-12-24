#include "TestHarness.hpp"
#include "UiTextSearch.hpp"

#include "engine/MakerTileGraph.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/MakerTileGraphView.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

constexpr Vec2 viewport { 1280.0f, 720.0f };

MakerTileGraph::Puzzle puzzle(
    std::string name,
    std::initializer_list<TileType> tiles)
{
    MakerTileGraph::Puzzle result { "id-" + name, std::move(name), {} };
    for (const auto tile : tiles)
        result.tiles.set(static_cast<std::size_t>(tile));
    return result;
}

std::vector<MakerTileGraph::Puzzle> campaign()
{
    return {
        puzzle("Harbor", { TileType::Ground, TileType::Rock, TileType::PressurePlate }),
        puzzle("Orchard", { TileType::Ground, TileType::Rock, TileType::PressurePlate, TileType::Gate }),
        puzzle("Quarry", { TileType::Ground, TileType::Rock }),
        puzzle("Summit", { TileType::Ground, TileType::Water }),
    };
}

const MakerTileGraph::Node* node(const MakerTileGraph& graph, TileType tile)
{
    const auto found =
        std::ranges::find(graph.nodes(), tile, &MakerTileGraph::Node::tile);
    return found == graph.nodes().end() ? nullptr : &*found;
}

uint32_t shared(const MakerTileGraph& graph, TileType a, TileType b)
{
    for (const auto& link : graph.links()) {
        const auto from = graph.nodes()[link.from].tile;
        const auto to = graph.nodes()[link.to].tile;
        if ((from == a && to == b) || (from == b && to == a))
            return link.puzzles;
    }
    return 0;
}

void testCounts()
{
    TEST("a tile and a pair of tiles count the puzzles that have them");
    const auto puzzles = campaign();
    MakerTileGraph graph;
    graph.build(puzzles, false);
    CHECK(graph.usedNodes().size() == 4);
    CHECK(graph.nodes().front().tile == TileType::Rock);
    CHECK(graph.mostPuzzles() == 3);
    CHECK(node(graph, TileType::PressurePlate)->puzzles == 2);
    CHECK(node(graph, TileType::Water)->puzzles == 1);
    CHECK(shared(graph, TileType::Rock, TileType::PressurePlate) == 2);
    CHECK(shared(graph, TileType::Rock, TileType::Gate) == 1);
    CHECK(shared(graph, TileType::Rock, TileType::Water) == 0);
    CHECK(graph.links().size() == 3);
    CHECK(graph.mostShared() == 2);
    CHECK(std::ranges::is_sorted(
        graph.links(), std::greater {}, &MakerTileGraph::Link::puzzles));

    // What no puzzle has is still listed, once for all of its variants.
    CHECK(node(graph, TileType::ConveyorUp) &&
          node(graph, TileType::ConveyorUp)->puzzles == 0);
    CHECK(!node(graph, TileType::ConveyorLeft));
    CHECK(!node(graph, TileType::Air) && !node(graph, TileType::Player));
    CHECK(!node(graph, TileType::Ground));

    graph.build(puzzles, true);
    CHECK(graph.nodes().front().tile == TileType::Ground);
    CHECK(graph.mostPuzzles() == 4);
    CHECK(shared(graph, TileType::Ground, TileType::Water) == 1);

    graph.build({}, false);
    CHECK(graph.usedNodes().empty() && graph.links().empty());
    CHECK(graph.mostPuzzles() == 0 && graph.mostShared() == 0);
    graph.arrange({ 100, 100 }, {});
}

void testArrangement()
{
    TEST("nodes stay inside, apart, and in the same places every time");
    std::vector<MakerTileGraph::Puzzle> puzzles;
    std::vector<TileType> tiles;
    for (const auto& definition : tileTypeDefinitions()) {
        MakerTileGraph all;
        all.build({}, false);
        if (node(all, definition.type) && tiles.size() < 24)
            tiles.push_back(definition.type);
    }
    for (std::size_t i = 0; i < 30; ++i) {
        puzzles.push_back(puzzle("p" + std::to_string(i), {}));
        for (std::size_t t = 0; t < tiles.size(); ++t) {
            if ((i * 7 + t * t) % (t / 3 + 2) == 0)
                puzzles.back().tiles.set(static_cast<std::size_t>(tiles[t]));
        }
    }
    MakerTileGraph graph;
    graph.build(puzzles, false);
    CHECK(graph.usedNodes().size() > 15);
    constexpr Vec2 size { 900, 560 };
    const std::vector<Vec2> boxes(graph.usedNodes().size(), { 100, 72 });
    graph.arrange(size, boxes);
    const auto first = graph;
    graph.arrange(size, boxes);
    for (std::size_t a = 0; a < graph.usedNodes().size(); ++a) {
        const Vec2 at = graph.nodes()[a].position;
        CHECK(at == first.nodes()[a].position);
        CHECK(at.x >= 49.9f && at.x <= size.x - 49.9f);
        CHECK(at.y >= 35.9f && at.y <= size.y - 35.9f);
        for (std::size_t b = a + 1; b < graph.usedNodes().size(); ++b) {
            const Vec2 apart = graph.nodes()[b].position - at;
            CHECK(std::abs(apart.x) > 99.0f || std::abs(apart.y) > 71.0f);
        }
    }
}

struct Screen {
    explicit Screen(const FontAtlas& font)
        : font(font)
        , ui(font)
    {
        view.open(campaign(), 0);
        (void)frame({});
    }

    MakerTileGraphAction frame(UiPointerInput pointer, MakerViewInput input = {})
    {
        ui.beginFrame(viewport, pointer);
        const auto action = view.draw(ui, viewport, 1.0f, "Test", input);
        ui.endFrame();
        return action;
    }

    MakerTileGraphAction click(Vec2 position, std::uint8_t clicks = 1)
    {
        (void)frame({ .position = position, .down = true, .pressedAt = position });
        MakerViewInput input;
        input.primaryReleaseClicks = clicks;
        return frame({ .position = position, .releasedAt = position }, input);
    }

    // Whether the last frame wrote exactly this.
    [[nodiscard]] bool wrote(std::string_view text) const
    {
        return uiTextSearch::find(ui, font, text).has_value();
    }

    const FontAtlas& font;
    UiContext ui;
    MakerTileGraphView view;
};

void testHoverAndSelect(const FontAtlas& font)
{
    TEST("pointing names the puzzles, and clicking lists them to load one");
    Screen screen(font);
    auto& view = screen.view;
    const auto rock = view.drawnAt(TileType::Rock);
    const auto pair = view.drawnAt(TileType::Rock, TileType::PressurePlate);
    CHECK(rock && pair);
    CHECK(!view.drawnAt(TileType::Rock, TileType::Water));
    CHECK(!view.drawnAt(TileType::ConveyorUp));
    if (!rock || !pair) return;
    CHECK(!screen.wrote("Harbor"));

    (void)screen.frame({ .position = *rock });
    (void)screen.frame({ .position = *rock });
    CHECK(screen.wrote("Used in 3 puzzles"));
    CHECK(screen.wrote("Harbor") && screen.wrote("Orchard") && screen.wrote("Quarry"));
    CHECK(!screen.wrote("Summit"));

    (void)screen.frame({ .position = *pair });
    (void)screen.frame({ .position = *pair });
    CHECK(screen.wrote("Used in 2 puzzles"));
    CHECK(screen.wrote("Harbor") && screen.wrote("Orchard"));
    CHECK(!screen.wrote("Quarry"));

    // Clicking keeps the list when the pointer has gone.
    CHECK(screen.click(*pair).command == MakerTileGraphAction::Command::None);
    (void)screen.frame({ .position = { 1, 1 } });
    CHECK(screen.wrote("Used in 2 puzzles"));
    CHECK(screen.wrote("Harbor") && screen.wrote("Orchard"));
    CHECK(!screen.wrote("Quarry"));

    const auto row = uiTextSearch::find(screen.ui, font, "Orchard");
    CHECK(row.has_value());
    if (!row) return;
    const Vec2 orchard = *row;
    CHECK(screen.click(orchard).command == MakerTileGraphAction::Command::None);
    const auto load = screen.click(orchard, 2);
    CHECK(load.command == MakerTileGraphAction::Command::Load);
    CHECK(load.puzzle == "id-Orchard");

    CHECK(view.clearSelection());
    CHECK(!view.clearSelection());
    (void)screen.frame({ .position = { 1, 1 } });
    CHECK(!screen.wrote("Orchard"));
    CHECK(screen.wrote("Tiles in 4 puzzles"));
}

void testReopening(const FontAtlas& font)
{
    TEST("the selection stays while the campaign still has it");
    Screen screen(font);
    (void)screen.click(*screen.view.drawnAt(TileType::Rock));
    screen.view.open(campaign(), 2);
    (void)screen.frame({ .position = { 1, 1 } });
    CHECK(screen.wrote("Quarry"));
    CHECK(screen.wrote("2 puzzles could not be read and are not counted."));
    screen.view.open({ puzzle("Summit", { TileType::Water }) }, 0);
    (void)screen.frame({ .position = { 1, 1 } });
    CHECK(!screen.view.clearSelection());
    CHECK(screen.view.drawnAt(TileType::Water).has_value());
    screen.view.open({}, 0);
    (void)screen.frame({ .position = { 1, 1 } });
    CHECK(!screen.view.drawnAt(TileType::Water));
}

} // namespace

int main()
{
    const auto font =
        FontAtlas::loadDefault(std::filesystem::path(SOKOBAN_TEST_ASSET_DIR));
    testCounts();
    testArrangement();
    testHoverAndSelect(font);
    testReopening(font);
    std::cout << "MakerTileGraphTests: " << checks - failures << " of "
              << checks << " checks passed\n";
    return failures != 0 ? 1 : 0;
}
