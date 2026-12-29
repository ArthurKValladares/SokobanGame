#include "TestHarness.hpp"

#include "engine/GameplayLoop.hpp"
#include "engine/LinkColors.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerPuzzleTiles.hpp"
#include "engine/MakerRecoveryStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"
#include "engine/ui/MakerElevatorShaft.hpp"
#include "engine/ui/MakerScreenBoundaries.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <limits>

namespace {

using namespace sokoban;

struct TemporaryDraftDirectory {
    std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("sokoban_maker_session_tests_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));

    ~TemporaryDraftDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

TileType tileAt(const MakerSession& session, GridPosition3 cell)
{
    return charToTileType(session.editor().documentLayers()
            .at(static_cast<std::size_t>(cell.z))
            .at(static_cast<std::size_t>(cell.y))
            .at(static_cast<std::size_t>(cell.x)))
        .value();
}

TileType tileAt(const Puzzle::Definition& definition, GridPosition3 cell)
{
    return charToTileType(definition.layers.at(static_cast<std::size_t>(cell.z))
        .at(static_cast<std::size_t>(cell.y)).at(static_cast<std::size_t>(cell.x))).value();
}

void testPaintingAcrossOverworldSeam()
{
    TEST("makerPaintingAcrossOverworldSeam");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(9, 7));
    CHECK(maker.overworld() && maker.showFullOverworld());
    CHECK(maker.currentScreenId() == 1);
    CHECK(!maker.hasUnsavedChanges());
    CHECK(!maker.canUndo());
    const auto layout = [&]() -> const OverworldLayout& { return maker.overworldLayout(); };
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 8, 3 }));
    CHECK(maker.continueStroke(GridPosition { 10, 3 }));
    CHECK(maker.endStroke());
    CHECK(layout().screens.size() == 2);
    if (layout().screens.size() != 2) return;
    const auto eastern = layout().screens.back();
    CHECK((eastern.slot == OverworldSlot { 1, 0 }));
    CHECK(tileAt(maker, { 8, 3, 1 }) == TileType::Wall);
    std::vector<std::vector<std::string>> expectedLayers(
        2, std::vector<std::string>(7, std::string(9, tileTypeToChar(TileType::Air))));
    expectedLayers[1][3][0] = tileTypeToChar(TileType::Wall);
    expectedLayers[1][3][1] = tileTypeToChar(TileType::Wall);
    CHECK(maker.overworldDefinition(eastern.id)->layers == expectedLayers);
    CHECK(maker.undo());
    CHECK(layout().screens.size() == 1);
    CHECK(tileAt(maker, { 8, 3, 1 }) == TileType::Air);
    CHECK(!maker.canUndo() && maker.canRedo() && !maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(layout().screens.size() == 2);
    CHECK(maker.overworldDefinition(eastern.id)->layers == expectedLayers);

    maker.toggleFullOverworld();
    CHECK(!maker.showFullOverworld());
    CHECK(!maker.beginStroke({ 9, 2 }));
    CHECK(!maker.pickTile({ 9, 3, 1 }));
    maker.toggleFullOverworld();
    CHECK(maker.showFullOverworld());
    CHECK(maker.pickTile({ 9, 3, 1 }));
    CHECK(maker.editor().selectedTile() == TileType::Wall);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(!maker.beginStroke({ -1, 2 }));
    CHECK(!maker.previewCell(GridPosition { 27, 0 }));
    CHECK(layout().screens.size() == 2);
    CHECK(maker.selectOverworldScreen(eastern.id));
    CHECK(maker.currentScreenSlot() == eastern.slot);
    CHECK(tileAt(maker, { 0, 3, 1 }) == TileType::Wall);
}

void testVisibleOverworldScreenBoundaries()
{
    TEST("visibleOverworldScreenBoundaries");
    const OverworldSlot active { -4, 8 };
    OverworldLayout layout {
        .screenWidth = 9, .screenHeight = 7,
        .screens = {
            { 1, {}, active }, { 2, {}, { -3, 8 } }, { 3, {}, { -3, 7 } },
            { 4, {}, { -2, 8 } }, // Two screens east.
        },
    };
    using Edge = std::pair<GridPosition, GridPosition>;
    const auto edges = [&](bool fullOverworld) {
        std::vector<Edge> result;
        forEachMakerScreenBoundary(layout, active, fullOverworld, [&](GridPosition from, GridPosition to) {
            result.emplace_back(from, to);
        });
        return result;
    };
    const auto single = edges(false);
    CHECK(single.size() == 4);
    CHECK(std::ranges::count(single, Edge { { 0, 0 }, { 9, 0 } }) == 1);
    CHECK(std::ranges::count(single, Edge { { 9, 0 }, { 9, 7 } }) == 1);
    CHECK(std::ranges::count(single, Edge { { 0, 7 }, { 9, 7 } }) == 1);
    CHECK(std::ranges::count(single, Edge { { 0, 0 }, { 0, 7 } }) == 1);

    const auto sparse = edges(true);
    CHECK(sparse.size() == 13);
    for (const auto& edge : sparse) CHECK(std::ranges::count(sparse, edge) == 1);
    CHECK(std::ranges::count(sparse, Edge { { 9, 0 }, { 9, 7 } }) == 1);
    CHECK(std::ranges::count(sparse, Edge { { 9, -7 }, { 18, -7 } }) == 1);
    CHECK(std::ranges::count(sparse, Edge { { 0, -7 }, { 9, -7 } }) == 0);
    CHECK(std::ranges::count(sparse, Edge { { 18, 0 }, { 27, 0 } }) == 1);

    layout.screens.clear();
    for (int y = -2; y <= 1; ++y)
        for (int x = -1; x <= 2; ++x)
            layout.screens.push_back({ .slot = { active.x + x, active.y + y } });
    const auto full = edges(true);
    CHECK(full.size() == 40);
    for (const auto& edge : full) CHECK(std::ranges::count(full, edge) == 1);

    const auto plane = planeFromPointNormal({}, { 1.0f, 0.0f, 0.0f });
    Vec3 from { -2.0f, 1.0f, 1.0f }, to { 2.0f, 3.0f, 1.0f };
    CHECK(clipMakerBoundaryToNearPlane(from, to, plane));
    CHECK((from == Vec3 { 0.0f, 2.0f, 1.0f }));
    std::swap(from, to);
    to = { -2.0f, 1.0f, 1.0f };
    CHECK(clipMakerBoundaryToNearPlane(from, to, plane));
    CHECK((to == Vec3 { 0.0f, 2.0f, 1.0f }));
    from.x = -1.0f;
    to.x = -2.0f;
    CHECK(!clipMakerBoundaryToNearPlane(from, to, plane));
}

void testElevatorShaftProjectionAndPicking()
{
    TEST("makerElevatorShaftProjectionAndPicking");
    const UiRect scene { { 10, 20 }, { 180, 130 } };
    const GridPosition3 cell { 2, 3, 2 };
    const auto project = [](Vec3 top) -> std::optional<Vec2> {
        return Vec2 { 10 * top.x, 120 + 2 * top.y - 25 * top.z };
    };
    FrameArena arena("test", 4096);
    const auto shaft = projectMakerElevatorShaft(arena, cell, 4, scene, project);
    CHECK(shaft.size() == 4);
    CHECK(shaft.front() == project({ 2.5f, 3.5f, config::elevatorPlatformHeight }));
    CHECK(shaft.back() == project({ 2.5f, 3.5f, 3.0f + config::elevatorPlatformHeight }));
    CHECK(!makerElevatorShaftNeedsElevation(shaft, 1.0f));
    CHECK(makerElevatorShaftNeedsElevation(shaft, 2.0f));
    CHECK(pickMakerElevatorLayer(shaft, scene, { 31, 50 }, 1.0f) == 3);
    CHECK(!pickMakerElevatorLayer(shaft, scene, { 36, 50 }, 1.0f));
    CHECK(!pickMakerElevatorLayer(shaft, scene, { 25, 19 }, 1.0f));

    const auto nearPlane = planeFromPointNormal({ 0, 0, 2 }, { 0, 0, 1 });
    const auto clipped = projectMakerElevatorShaft(arena, cell, 6, scene, project, nearPlane);
    CHECK(!clipped.front() && !clipped[1] && !clipped.back());
    CHECK(clipped[2] == shaft[2]);
    CHECK(makerElevatorShaftNeedsElevation(clipped, 1.0f));
    CHECK(!pickMakerElevatorLayer(clipped, scene, *shaft[0], 1.0f));

    const auto topDown = projectMakerElevatorShaft(arena, cell, 3, scene, [](Vec3 top) {
        return std::optional { Vec2 { top.x * 10, top.y * 10 } };
    });
    CHECK(makerElevatorShaftNeedsElevation(topDown, 1.0f));
    const auto missing = projectMakerElevatorShaft(arena, cell, 2, scene, [](Vec3 top) -> std::optional<Vec2> {
        if (top.z == config::elevatorPlatformHeight) return std::nullopt;
        return Vec2 { 25, std::numeric_limits<float>::quiet_NaN() };
    });
    CHECK(!missing[0] && !missing[1]);
}

void testOverworldLorekeeperAndMetadata()
{
    TEST("makerOverworldLorekeeperAndMetadata");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(9, 7));
    CHECK(!maker.buildOverworldPlaytestMap());
    maker.selectTile(TileType::Bard);
    CHECK(maker.editor().selectedTile() == TileType::Player);
    CHECK(maker.beginStroke({ 2, 3 }));
    CHECK(maker.endStroke());
    CHECK(tileAt(maker, { 2, 3, 1 }) == TileType::Player);
    CHECK(maker.editor().character() == CharacterType::Lorekeeper);

    CHECK(maker.beginStroke({ -1, 3 }));
    CHECK(maker.endStroke());
    CHECK(maker.overworldLayout().screens.size() == 2);
    if (maker.overworldLayout().screens.size() != 2) return;
    const auto west = maker.overworldLayout().screens.back();
    CHECK((west.slot == OverworldSlot { -1, 0 }));
    CHECK(tileAt(*maker.overworldDefinition(west.id), { 8, 3, 1 }) == TileType::Player);
    CHECK(tileAt(maker, { 2, 3, 1 }) == TileType::Air);
    CHECK(maker.undo());
    CHECK(!maker.overworldDefinition(west.id));
    CHECK(tileAt(maker, { 2, 3, 1 }) == TileType::Player);
    CHECK(maker.redo());
    CHECK(tileAt(*maker.overworldDefinition(west.id), { 8, 3, 1 }) == TileType::Player);
    CHECK(tileAt(maker, { 2, 3, 1 }) == TileType::Air);

    maker.selectTile(TileType::WardrobeLorekeeper);
    CHECK(maker.beginStroke({ -2, 3 }));
    CHECK(maker.endStroke());
    CHECK(tileAt(*maker.overworldDefinition(west.id), { 7, 3, 1 }) == TileType::WardrobeLorekeeper);
    maker.selectTile(TileType::LecternNorth);
    CHECK(maker.beginStroke({ 4, 3 }));
    CHECK(maker.endStroke());
    CHECK(maker.editLectern({ 4, 3, 1 }, "Welcome to the overworld."));
    CHECK(maker.editor().lecterns().size() == 1);
    if (maker.editor().lecterns().size() != 1) return;
    CHECK(maker.editor().lecterns().front().text == "Welcome to the overworld.");

    maker.selectPuzzleSelectorBrush();
    CHECK(maker.placingSelector());
    CHECK(maker.beginStroke({ 5, 3 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().selectors().size() == 1);
    if (maker.editor().selectors().size() != 1) return;
    maker.setTool(MakerSession::Tool::Paint);
    CHECK(!maker.placingSelector());

    const auto map = maker.buildOverworldPlaytestMap();
    CHECK(map && map->startScreen() == west.id && map->selectors().size() == 1);
    CHECK(maker.saveDraft(store, "New Overworld") == MakerSession::SaveDraftResult::Saved);
    CHECK(!maker.hasUnsavedChanges());
    MakerSession reopened;
    CHECK(reopened.newOverworldDraft(9, 7));
    CHECK(reopened.loadDraft(store, "New Overworld"));
    CHECK(reopened.currentScreenId() == west.id);
    const GridPosition3 neighboringBook { 13, 3, 1 };
    const auto* lectern = reopened.lecternAt(neighboringBook);
    CHECK(lectern && lectern->text == "Welcome to the overworld.");
    CHECK(reopened.editLectern(neighboringBook, "From the west."));
    CHECK(reopened.undo());
    CHECK(reopened.selectOverworldScreen(1));
    CHECK(reopened.editor().lecterns().size() == 1);
    CHECK(reopened.editor().selectors().size() == 1);
    CHECK(!reopened.hasUnsavedChanges());
}

void testPuzzleLecternAndWardrobe()
{
    TEST("makerPuzzleLecternAndWardrobe");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(6, 3));
    const auto place = [&](TileType tile, GridPosition cell) {
        maker.selectTile(tile);
        CHECK(maker.beginStroke(cell));
        CHECK(maker.endStroke());
    };
    place(TileType::Player, { 0, 1 });
    place(TileType::End, { 5, 1 });
    place(TileType::WardrobeEngineer, { 2, 1 });
    place(TileType::LecternEast, { 3, 1 });
    const GridPosition3 book { 3, 1, 1 };
    const GridPosition3 wardrobe { 2, 1, 1 };
    const std::string text = "Take the stairs.\nChange clothes first.";
    CHECK(!maker.lecternAt(wardrobe) && !maker.editLectern(wardrobe, text));
    CHECK(maker.editLectern(book, text));
    const auto revision = maker.editRevision();
    CHECK(maker.editLectern(book, text) && maker.editRevision() == revision);
    CHECK(maker.undo());
    CHECK(maker.lecternAt(book) && maker.lecternAt(book)->text.empty());
    CHECK(maker.undo() && !maker.lecternAt(book));
    CHECK(maker.redo() && maker.redo());
    CHECK(maker.lecternAt(book) && maker.lecternAt(book)->text == text);

    CHECK(maker.saveDraft(store, "Changing room") == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.loadDraft(store, "Changing room"));
    CHECK(loaded.lecternAt(book) && loaded.lecternAt(book)->text == text);
    const auto puzzleBoard = loaded.buildPlaytestPuzzle();
    CHECK(puzzleBoard.has_value());
    if (!puzzleBoard) return;
    CHECK(puzzleBoard->authoredTileAt(book) == TileType::LecternEast);
    CHECK(puzzleBoard->lecternAt(book) && puzzleBoard->lecternAt(book)->text == text);
    CHECK(puzzleBoard->wardrobeAt(wardrobe) && puzzleBoard->wardrobeAt(wardrobe)->character == CharacterType::Engineer);
}

void testLevelTypeAndBakedIslands()
{
    TEST("makerLevelTypeAndBakedIslands");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(6, 3));
    const auto place = [&](TileType tile, GridPosition cell) {
        maker.selectTile(tile);
        CHECK(maker.beginStroke(cell));
        CHECK(maker.endStroke());
    };
    place(TileType::Player, { 0, 1 });
    place(TileType::End, { 5, 1 });
    CHECK(maker.editor().levelType() == LevelType::Floating);

    // Whoever owns the session places the islands; this one puts one island
    // per column of the board, so a change to the board shows in the bake.
    std::vector<uint32_t> seeds;
    maker.setBackgroundIslandBaker(
        [&](const Puzzle::Definition& definition, uint32_t seed) {
            seeds.push_back(seed);
            std::vector<BackgroundIsland> islands;
            for (std::size_t x = 0; x < definition.layers.front().front().size(); ++x) {
                islands.push_back({ .position = { static_cast<float>(x), 0.0f, -40.0f },
                                    .key = seed + static_cast<uint32_t>(x) });
            }
            return std::optional { std::move(islands) };
        });

    // Test play and saving both bake, under one seed that stays.
    const auto revision = maker.editRevision();
    const auto played = maker.buildPlaytestPuzzle();
    CHECK(played && played->backgroundIslands().size() == 6);
    CHECK(seeds.size() == 1 && seeds.front() != 0);
    CHECK(maker.backgroundIslandSeed() == seeds.front());
    // Baking is no edit.
    CHECK(maker.editRevision() == revision);
    CHECK(maker.saveDraft(store, "Islands") == MakerSession::SaveDraftResult::Saved);
    CHECK(!maker.hasUnsavedChanges());
    CHECK(seeds.size() == 2 && seeds.back() == seeds.front());
    {
        MakerSession loaded;
        CHECK(loaded.loadDraft(store, "Islands"));
        CHECK(loaded.editor().levelType() == LevelType::Floating);
        CHECK(loaded.backgroundIslandSeed() == seeds.front());
        const auto& islands = loaded.editor().backgroundIslands().islands;
        CHECK(islands && islands->size() == 6);
        // With nobody to bake for it, a session plays what was saved.
        const auto replayed = loaded.buildPlaytestPuzzle();
        CHECK(replayed && replayed->backgroundIslands().size() == 6);
        CHECK(!loaded.hasUnsavedChanges());
    }

    // Which islands they are is an edit of its own and moves none of them.
    CHECK(!maker.setIslandBiome(IslandBiome::Woodland));
    CHECK(maker.setIslandBiome(IslandBiome::Snow));
    CHECK(maker.hasUnsavedChanges());
    const auto snowy = maker.buildPlaytestPuzzle();
    CHECK(snowy && snowy->islandBiome() == IslandBiome::Snow);
    CHECK(snowy && played && snowy->backgroundIslands() == played->backgroundIslands());
    CHECK(maker.saveDraft(store, "Snowy") == MakerSession::SaveDraftResult::Saved);
    {
        MakerSession loaded;
        CHECK(loaded.loadDraft(store, "Snowy"));
        CHECK(loaded.editor().islandBiome() == IslandBiome::Snow);
        CHECK(!loaded.hasUnsavedChanges());
    }
    CHECK(maker.undo());
    CHECK(maker.editor().islandBiome() == IslandBiome::Woodland);
    CHECK(seeds.back() == seeds.front());

    // Undoing to before the seed was chosen keeps the seed.
    CHECK(maker.undo() && maker.undo());
    CHECK(maker.backgroundIslandSeed() == seeds.front());
    CHECK(maker.redo() && maker.redo());

    // A grounded level keeps no islands, in play or in its file.
    const std::size_t bakes = seeds.size();
    CHECK(maker.setLevelType(LevelType::Grounded));
    CHECK(!maker.setLevelType(LevelType::Grounded));
    CHECK(maker.hasUnsavedChanges());
    const auto grounded = maker.buildPlaytestPuzzle();
    CHECK(grounded && grounded->levelType() == LevelType::Grounded);
    CHECK(grounded && grounded->backgroundIslands().empty());
    CHECK(maker.saveDraft(store, "Islands", true) == MakerSession::SaveDraftResult::Saved);
    CHECK(seeds.size() == bakes);
    {
        MakerSession loaded;
        CHECK(loaded.loadDraft(store, "Islands"));
        CHECK(loaded.editor().levelType() == LevelType::Grounded);
        CHECK(!loaded.editor().backgroundIslands().islands);
    }
    // And one undo brings the sky back.
    CHECK(maker.undo());
    CHECK(maker.editor().levelType() == LevelType::Floating);
    CHECK(maker.hasUnsavedChanges());
    const auto floating = maker.buildPlaytestPuzzle();
    CHECK(floating && floating->backgroundIslands().size() == 6);
    CHECK(seeds.back() == seeds.front());
}

void testLockedOverworldLayerDoesNotFallBackInNeighbors()
{
    TEST("makerLockedOverworldLayerDoesNotFallBackInNeighbors");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    store.saveOverworld("Uneven", {
        .layout = OverworldLayout { .screenWidth = 2, .screenHeight = 2, .screens = {
            { .id = 1, .file = "screen1.scr" },
            { .id = 2, .file = "screen2.scr", .slot = { 1, 0 } },
        } },
        .definitions = {
            { .screen = 1, .definition = { .layers = { { "..", ".." }, { "  ", "  " }, { "  ", "  " } } } },
            { .screen = 2, .definition = { .layers = { { "..", ".." }, { "# ", "  " } } } },
        },
    });
    MakerSession maker;
    CHECK(maker.newOverworldDraft(9, 7));
    CHECK(maker.loadDraft(store, "Uneven"));
    maker.stepLayer(1);
    CHECK(maker.editor().activeLayer() == 2);
    maker.toggleLayerLock();
    constexpr GridPosition3 neighbor { 2, 0, 1 };
    CHECK(!maker.pickTile(neighbor));
    CHECK(!maker.previewCell(neighbor, MakerSession::StrokeMode::Delete));
    CHECK(!maker.previewCell(neighbor, MakerSession::StrokeMode::Replace));
    CHECK(!maker.hasUnsavedChanges());
    maker.toggleLayerLock();
    CHECK(maker.pickTile(neighbor));
    CHECK(maker.previewCell(neighbor, MakerSession::StrokeMode::Delete) == neighbor);

    // The editor loaded for a neighbour's preview is kept between hovers. It
    // must still follow the lock, and an edit to that screen.
    CHECK(maker.previewCell(neighbor, MakerSession::StrokeMode::Delete) == neighbor);
    maker.toggleLayerLock();
    CHECK(!maker.previewCell(neighbor, MakerSession::StrokeMode::Delete));
    maker.toggleLayerLock();
    CHECK(maker.beginStroke(neighbor, MakerSession::StrokeMode::Delete));
    CHECK(maker.endStroke());
    CHECK(maker.previewCell(neighbor, MakerSession::StrokeMode::Delete) == (GridPosition3 { 2, 0, 0 }));
}

void testPuzzleSelectorAttachmentsAndUnlockLinks()
{
    TEST("makerPuzzleSelectorAttachmentsAndUnlockLinks");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession puzzle;
    CHECK(puzzle.newDraft(3, 3));
    CHECK(puzzle.saveDraft(store, "First Puzzle") == MakerSession::SaveDraftResult::Saved);
    CHECK(puzzle.saveDraft(store, "Second Puzzle") == MakerSession::SaveDraftResult::Saved);
    CHECK(puzzle.saveDraft(store, "Final Puzzle") == MakerSession::SaveDraftResult::Saved);
    const auto finalPuzzleId = puzzle.draftId();
    CHECK(finalPuzzleId.has_value());
    if (!finalPuzzleId) return;

    MakerSession maker;
    CHECK(maker.newOverworldDraft(9, 7));
    const auto paint = [&](GridPosition3 cell) {
        CHECK(maker.beginStroke(cell, MakerSession::StrokeMode::Brush));
        CHECK(maker.endStroke());
    };
    maker.selectTile(TileType::Player);
    paint({ 1, 1, 1 });
    constexpr GridPosition3 first { 7, 3, 1 };
    constexpr GridPosition3 second { 8, 3, 1 };
    constexpr GridPosition3 final { 9, 3, 1 };
    maker.stepLayer(-1);
    maker.selectTile(TileType::Ground);
    paint({ final.x, final.y, 0 });
    maker.stepLayer(1);
    maker.selectPuzzleSelectorBrush();
    paint(first);
    paint(second);
    paint(final);

    CHECK(maker.attachSelectorPuzzle(first, std::string("First Puzzle")));
    CHECK(maker.attachSelectorPuzzle(second, std::string("Second Puzzle")));
    CHECK(maker.attachSelectorPuzzle(final, std::string("Final Puzzle"), finalPuzzleId));
    CHECK(maker.undo());
    const auto* selector = maker.puzzleSelectorAt(final);
    CHECK(selector && !selector->draftName);
    CHECK(maker.redo());
    selector = maker.puzzleSelectorAt(final);
    CHECK(selector && selector->draftName == "Final Puzzle" && selector->draftId == finalPuzzleId);

    maker.setTool(MakerSession::Tool::ConnectSelectors);
    CHECK(maker.clickPuzzleSelectorConnection(first));
    CHECK(maker.clickPuzzleSelectorConnection(final));
    maker.clearPuzzleSelectorSource();
    CHECK(maker.clickPuzzleSelectorConnection(second));
    CHECK(maker.clickPuzzleSelectorConnection(final));
    CHECK(maker.clickPuzzleSelectorConnection(final));
    CHECK(maker.puzzleSelectorConnections().size() == 1);
    CHECK(maker.clickPuzzleSelectorConnection(final));
    maker.clearPuzzleSelectorSource();
    CHECK(maker.clickPuzzleSelectorConnection(final));
    CHECK(!maker.clickPuzzleSelectorConnection(first));
    CHECK(!maker.clickPuzzleSelectorConnection(final));
    auto connections = maker.puzzleSelectorConnections();
    CHECK(connections.size() == 2);
    CHECK(std::ranges::any_of(connections, [&](const auto& link) {
        return link.source == first && link.destination == final;
    }));
    CHECK(std::ranges::any_of(connections, [&](const auto& link) {
        return link.source == second && link.destination == final;
    }));
    maker.toggleFullOverworld();
    CHECK(!maker.puzzleSelectorAt(final));
    CHECK(maker.puzzleSelectorConnections().empty());
    // Properties lists links even when the remote screen is hidden.
    CHECK(maker.puzzleSelectorAt(final, false));
    CHECK(maker.puzzleSelectorConnections(false).size() == 2);
    maker.toggleFullOverworld();

    CHECK(maker.saveDraft(store, "Puzzle Tour") == MakerSession::SaveDraftResult::Saved);
    const auto renamed = store.renamePuzzle(*finalPuzzleId, "Renamed Finale");
    CHECK(renamed.id == *finalPuzzleId);
    MakerSession reopened;
    CHECK(reopened.newOverworldDraft(9, 7));
    CHECK(reopened.loadDraft(store, "Puzzle Tour"));
    const auto map = reopened.buildOverworldPlaytestMap();
    CHECK(map && map->selectors().size() == 3);
    if (!map || map->selectors().size() != 3) return;
    const auto& selectors = map->selectors();
    const auto firstRuntime = std::ranges::find(selectors, first, &OverworldSelectorRuntime::globalCell);
    const auto secondRuntime = std::ranges::find(selectors, second, &OverworldSelectorRuntime::globalCell);
    const auto finalRuntime = std::ranges::find(selectors, final, &OverworldSelectorRuntime::globalCell);
    CHECK(firstRuntime != selectors.end() && secondRuntime != selectors.end() && finalRuntime != selectors.end());
    if (firstRuntime == selectors.end() || secondRuntime == selectors.end() || finalRuntime == selectors.end()) return;
    CHECK(firstRuntime->draftName == "First Puzzle" && firstRuntime->prerequisites.empty());
    CHECK(finalRuntime->draftName == "Final Puzzle" && finalRuntime->draftId == finalPuzzleId);
    const auto linked = store.resolvePuzzle(finalRuntime->draftId, finalRuntime->draftName);
    CHECK(linked && linked->name == "Renamed Finale");
    const auto validatesName = [&](std::string_view name) { return store.findPuzzleByName(name).has_value(); };
    const auto validatesId = [&](std::string_view id) { return store.findPuzzleById(id).has_value(); };
    CHECK(reopened.problems(validatesName, validatesId).empty());
    CHECK(finalRuntime->prerequisites.size() == 2);
    CHECK(std::ranges::find(finalRuntime->prerequisites, firstRuntime->runtimeId) != finalRuntime->prerequisites.end());
    CHECK(std::ranges::find(finalRuntime->prerequisites, secondRuntime->runtimeId) != finalRuntime->prerequisites.end());

    reopened.setTool(MakerSession::Tool::Erase);
    CHECK(reopened.beginStroke(first, MakerSession::StrokeMode::Delete));
    CHECK(reopened.endStroke());
    CHECK(!reopened.puzzleSelectorAt(first));
    CHECK(reopened.puzzleSelectorConnections().size() == 1);
    CHECK(reopened.buildOverworldPlaytestMap().has_value());
    CHECK(reopened.undo());
    CHECK(reopened.puzzleSelectorConnections().size() == 2);

    const auto eastId = reopened.overworldLayout().screens.back().id;
    CHECK(reopened.moveOverworldScreen(eastId, { -2, 3 }));
    constexpr GridPosition3 movedFinal { -18, 24, 1 };
    const auto* movedSelector = reopened.puzzleSelectorAt(movedFinal);
    CHECK(movedSelector && movedSelector->draftName == "Final Puzzle" && movedSelector->prerequisites.size() == 2);
    const auto movedLinks = reopened.puzzleSelectorConnections();
    CHECK(movedLinks.size() == 2);
    for (const auto& link : movedLinks) CHECK(link.destination == movedFinal);
    reopened.toggleFullOverworld();
    CHECK(!reopened.puzzleSelectorAt(movedFinal) && reopened.puzzleSelectorConnections().empty());
    reopened.toggleFullOverworld();
    CHECK(reopened.selectOverworldScreen(eastId));
    CHECK(reopened.deleteOverworldScreen(1));
    const auto* remainingSelector = reopened.puzzleSelectorAt({ 0, 3, 1 });
    CHECK(remainingSelector && remainingSelector->prerequisites.empty());
    CHECK(reopened.undo());
    CHECK(reopened.puzzleSelectorConnections().size() == 2);
}

void testOverworldPortalsPairAcrossScreens()
{
    TEST("makerOverworldPortalsPairAcrossScreens");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(9, 7));
    const auto noStart = maker.problems();
    CHECK(noStart.size() == 1 && noStart.front().kind == MakerSession::ProblemKind::MissingPlayerStart &&
        noStart.front().screen == 1 && !noStart.front().cell);
    constexpr GridPosition3 first { 4, 3, 1 };
    constexpr GridPosition3 second { 2, -3, 1 };
    const auto paint = [&](GridPosition3 cell, TileType tile) {
        maker.selectTile(tile);
        CHECK(maker.beginStroke(cell, MakerSession::StrokeMode::Brush));
        CHECK(maker.endStroke());
    };
    paint({ 1, 2, 1 }, TileType::Player);
    paint(first, TileType::PortalEast);
    paint(second, TileType::PortalSouth);
    const auto secondScreen = std::ranges::find(
        maker.overworldLayout().screens, OverworldSlot { 0, -1 }, &OverworldScreenSpec::slot);
    CHECK(secondScreen != maker.overworldLayout().screens.end());
    if (secondScreen == maker.overworldLayout().screens.end()) return;
    const auto northId = secondScreen->id;
    const auto unpaired = maker.problems();
    CHECK(unpaired.size() == 2);
    CHECK(std::ranges::any_of(unpaired, [&](const auto& problem) {
        return problem.kind == MakerSession::ProblemKind::UnpairedPortal && problem.screen == northId &&
            problem.cell == GridPosition3 { second.x, second.y + 7, second.z };
    }));

    const auto checkRuntime = [&](MakerSession& session, bool paired) {
        const auto world = session.buildOverworldPlaytestMap();
        CHECK(world.has_value());
        if (!world) return;
        const auto from = world->toGlobal(1, first);
        const auto to = world->toGlobal(northId, { second.x, second.y + 7, second.z });
        CHECK(from && to);
        if (!from || !to) return;
        CHECK(world->board().portalExit(*from) == (paired ? to : std::nullopt));
        CHECK(world->board().portalExit(*to) == (paired ? from : std::nullopt));
    };
    checkRuntime(maker, false);
    maker.setTool(MakerSession::Tool::Connect);
    CHECK(maker.connectCell(first));
    CHECK(maker.linkTargetAt(second).has_value());
    CHECK(maker.connectCell(second));
    CHECK(maker.overworldPortalPeers(first) == (std::vector<GridPosition3> { second }));
    CHECK(maker.overworldPortalPeers(second) == (std::vector<GridPosition3> { first }));
    const auto* firstPortal = maker.overworldPortalAt(first);
    const auto* secondPortal = maker.overworldPortalAt(second);
    CHECK(firstPortal && secondPortal && firstPortal->overworldPair != 0 &&
        firstPortal->overworldPair == secondPortal->overworldPair);
    checkRuntime(maker, true);
    CHECK(maker.problems().empty());

    constexpr Vec3 color { 0.9f, 0.15f, 0.23f };
    CHECK(maker.recolorSelectedLinkGroup(color));
    const auto checkColor = [&](MakerSession& session, GridPosition3 cell) {
        const auto* portal = session.overworldPortalAt(cell);
        CHECK(portal && linkColors::same(portal->color, color));
    };
    checkColor(maker, first);
    checkColor(maker, second);
    CHECK(maker.saveDraft(store, "Across the seam") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.disconnectSelectedLink());
    CHECK(maker.overworldPortalPeers(first).empty());
    CHECK(maker.overworldPortalPeers(second).empty());
    checkRuntime(maker, false);
    CHECK(maker.undo());
    checkRuntime(maker, true);
    CHECK(!maker.hasUnsavedChanges());

    MakerSession reopened;
    CHECK(reopened.newOverworldDraft(9, 7));
    CHECK(reopened.loadDraft(store, "Across the seam"));
    CHECK(reopened.currentScreenId() == 1);
    CHECK(reopened.overworldPortalPeers(first) == (std::vector<GridPosition3> { second }));
    checkColor(reopened, second);
    checkRuntime(reopened, true);
    reopened.setTool(MakerSession::Tool::Connect);
    CHECK(reopened.connectCell(first));
    CHECK(reopened.selectOverworldScreen(northId));
    CHECK(reopened.selectedLinkEndpoint() == (PuzzleEditor::LinkEndpoint {
        { first.x, first.y + 7, first.z }, PuzzleEditor::LinkEndpointKind::Portal }));
    CHECK(!reopened.moveOverworldScreen(northId, { 0, 0 }));
    CHECK(!reopened.moveOverworldScreen(northId, { 128, 0 }));
    CHECK(!reopened.canUndo());
    CHECK(!reopened.hasUnsavedChanges());
    CHECK(reopened.moveOverworldScreen(northId, { 1, 0 }));
    CHECK(reopened.currentScreenId() == northId);
    CHECK((reopened.currentScreenSlot() == OverworldSlot { 1, 0 }));
    checkRuntime(reopened, true);
    CHECK(reopened.undo());
    CHECK((reopened.currentScreenSlot() == OverworldSlot { 0, -1 }));
    CHECK(!reopened.canUndo());
    CHECK(reopened.redo());
    CHECK(reopened.deleteOverworldScreen(northId));
    CHECK(reopened.currentScreenId() == 1);
    CHECK(reopened.overworldLayout().screens.size() == 1);
    const auto* orphan = reopened.overworldPortalAt(first);
    CHECK(orphan && orphan->overworldPair == 0 && reopened.overworldPortalPeers(first).empty());
    CHECK(!reopened.deleteOverworldScreen(1));
    const auto orphaned = reopened.problems();
    CHECK(orphaned.size() == 1 && orphaned.front().kind == MakerSession::ProblemKind::UnpairedPortal &&
        orphaned.front().screen == 1 && orphaned.front().cell == first);
    CHECK(reopened.undo());
    CHECK(reopened.problems().empty());
    checkRuntime(reopened, true);
    CHECK(reopened.redo());
    CHECK(!reopened.overworldDefinition(northId));
}

void testPuzzleProblemsFollowLiveEdits()
{
    TEST("makerPuzzleProblemsFollowLiveEdits");
    using Kind = MakerSession::ProblemKind;
    MakerSession maker;
    CHECK(maker.newDraft(6, 6));
    const auto empty = maker.problems();
    CHECK(empty.size() == 1 && empty.front().kind == Kind::MissingPlayerStart &&
        !empty.front().screen && !empty.front().cell);
    constexpr GridPosition3 first { 1, 1, 1 }, second { 3, 1, 1 }, start { 1, 2, 1 };
    maker.selectTile(TileType::PortalEast);
    CHECK(maker.beginStroke(first, MakerSession::StrokeMode::Brush));
    const auto duringStroke = maker.problems();
    CHECK(maker.strokeActive());
    CHECK(duringStroke.size() == 2 && duringStroke.back().kind == Kind::UnpairedPortal &&
        duringStroke.back().cell == first && !duringStroke.back().screen);
    CHECK(maker.endStroke());
    maker.selectTile(TileType::Druid);
    CHECK(maker.beginStroke(start, MakerSession::StrokeMode::Brush));
    CHECK(maker.problems().size() == 1);
    CHECK(maker.endStroke());
    maker.selectTile(TileType::PortalWest);
    CHECK(maker.beginStroke(second, MakerSession::StrokeMode::Brush));
    CHECK(maker.endStroke());
    maker.setTool(MakerSession::Tool::Connect);
    CHECK(maker.connectCell(first));
    CHECK(maker.connectCell(second));
    CHECK(maker.problems().empty());
    CHECK(maker.undo());
    CHECK(maker.problems().size() == 2);
    CHECK(maker.redo());
    CHECK(maker.problems().empty());
}

void testRecoverArchivedOverworldScreens()
{
    TEST("recoverArchivedOverworldScreens");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerRecoveryStore recovery(directory.root / "recovery");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(3, 3));
    maker.selectTile(TileType::Player);
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(maker.endStroke());
    maker.selectTile(TileType::LecternNorth);
    CHECK(maker.beginStroke({ 3, 1 }));
    CHECK(maker.endStroke());
    const auto east = maker.overworldLayout().screens.back().id;
    CHECK(maker.selectOverworldScreen(east));
    CHECK(maker.editLectern({ 0, 1, 1 }, "Under the old oak."));
    maker.selectPuzzleSelectorBrush();
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.attachSelectorPuzzle({ 1, 1, 1 }, "Trail", "trail-id"));
    const auto original = *maker.overworldDefinition(east);

    CHECK(maker.deleteOverworldScreen(east));
    CHECK(maker.archivedOverworldScreens() == std::vector<OverworldScreenId>{east});
    CHECK(!maker.overworldDefinition(east));
    const auto playtest = maker.buildOverworldPlaytestMap();
    CHECK(playtest && playtest->screens().size() == 1 && playtest->selectors().empty());
    CHECK(maker.undo() && maker.archivedOverworldScreens().empty());
    CHECK(maker.overworldDefinition(east) && *maker.overworldDefinition(east) == original);
    CHECK(maker.redo() && !maker.overworldDefinition(east));
    recovery.save(maker.recoverySnapshot());
    CHECK(maker.saveDraft(store, "Forest") == MakerSession::SaveDraftResult::Saved);

    MakerSession reopened;
    CHECK(reopened.newOverworldDraft(3, 3) && reopened.loadDraft(store, "Forest"));
    const auto revision = reopened.editRevision();
    CHECK(!reopened.restoreOverworldScreen(east, {0, 0}));
    CHECK(!reopened.restoreOverworldScreen(east, {128, 0}));
    CHECK(!reopened.restoreOverworldScreen(east + 1, {0, 1}));
    CHECK(reopened.editRevision() == revision && !reopened.hasUnsavedChanges());
    reopened.selectTile(TileType::Wall);
    CHECK(reopened.beginStroke({ 3, 0 }) && reopened.endStroke());
    CHECK(reopened.overworldLayout().screens.back().id != east);
    CHECK(reopened.restoreOverworldScreen(east, {0, -1}));
    CHECK(reopened.currentScreenId() == east && (reopened.currentScreenSlot() == OverworldSlot{0, -1}));
    CHECK(reopened.archivedOverworldScreens().empty() && reopened.hasUnsavedChanges());
    CHECK(reopened.overworldDefinition(east) && *reopened.overworldDefinition(east) == original);
    CHECK(reopened.undo() && reopened.archivedOverworldScreens() == std::vector<OverworldScreenId>{east});
    CHECK(reopened.redo() && reopened.archivedOverworldScreens().empty());
    CHECK(reopened.saveDraft(store, "Forest", true) == MakerSession::SaveDraftResult::Saved);
    CHECK(reopened.loadDraft(store, "Forest") && reopened.archivedOverworldScreens().empty());
    CHECK(reopened.overworldDefinition(east) && *reopened.overworldDefinition(east) == original);
    const auto snapshot = recovery.load(MakerRecoveryKind::Overworld);
    CHECK(snapshot && reopened.restoreRecovery(*snapshot));
    CHECK(reopened.restoreOverworldScreen(east, {1, 0}));
    CHECK(reopened.overworldDefinition(east) && *reopened.overworldDefinition(east) == original);
}

void testRepositoryScreenArchiveSurvivesHistoryAndEditing()
{
    TEST("repositoryScreenArchiveSurvivesHistoryAndEditing");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(3, 3));
    const auto original = *maker.overworldDefinition(1);
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 1, 1 }) && maker.endStroke());
    CHECK(maker.undo());
    maker.setRepositoryArchivedScreenIds({8, 8, 1, 0});
    CHECK(maker.archivedOverworldScreens() == std::vector<OverworldScreenId>{8});
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(maker.archivedOverworldScreens() == std::vector<OverworldScreenId>{8});
    CHECK(maker.overworldDraft().archivedScreens.empty() && !maker.hasLocalArchivedScreen(8));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({3, 0}) && maker.endStroke());
    CHECK(maker.overworldLayout().screens.back().id == 9);
    CHECK(maker.undo());
    maker.setRepositoryArchivedScreenIds({8, std::numeric_limits<OverworldScreenId>::max()});
    CHECK(maker.beginStroke({3, 0}) && maker.endStroke());
    CHECK(maker.overworldLayout().screens.back().id == 2);
    CHECK(maker.undo());
    maker.setRepositoryArchivedScreenIds({8});
    CHECK(!maker.restoreOverworldScreen({1, original, "active-id"}, {-1, 0}));
    CHECK(maker.restoreOverworldScreen({8, original, "archive-hash"}, {-1, 0}));
    CHECK(maker.archivedOverworldScreens().empty());
    CHECK(maker.undo() && maker.archivedOverworldScreens() == std::vector<OverworldScreenId>{8});
    CHECK(maker.redo());
    CHECK(maker.selectOverworldScreen(8));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 0, 0 }) && maker.endStroke());
    CHECK(maker.saveDraft(store, "Official") == MakerSession::SaveDraftResult::Saved);
    const auto saved = store.loadOverworld("Official");
    CHECK(saved.archivedScreens.empty());
    CHECK(saved.definitions.back().sourceFingerprint == "archive-hash");
    CHECK(saved.definitions.back().definition != original);
    CHECK(maker.deleteOverworldScreen(8));
    CHECK(maker.hasLocalArchivedScreen(8));
    CHECK(maker.saveDraft(store, "Official", true) == MakerSession::SaveDraftResult::Saved);
    const auto archived = store.loadOverworld("Official").archivedScreens;
    CHECK(archived.size() == 1 && archived.front().sourceFingerprint == "archive-hash");
    CHECK(maker.restoreOverworldScreen({8, original, "older-version"}, {-1, 0}));
    CHECK(maker.overworldDefinition(8) && *maker.overworldDefinition(8) == saved.definitions.back().definition);

    auto duplicate = saved;
    duplicate.archivedScreens = archived;
    checkThrows([&] { store.saveOverworld("Duplicate", duplicate); }, "active ID in screen archive");
}

void testRestoreScreenIntoChangedMap()
{
    TEST("restoreScreenIntoChangedMap");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(3, 3));
    auto map = maker.overworldDraft();
    auto& active = map.definitions.front().definition;
    auto archived = active;
    active.layers.push_back(active.layers.back());
    active.waterLayer = 2;
    active.layers[1][1][1] = tileTypeToChar(TileType::Player);
    active.layers[1][0][0] = tileTypeToChar(TileType::PortalNorth);
    active.layers[1][0][1] = tileTypeToChar(TileType::PortalSouth);
    active.portals = { { .cell = {0, 0, 1}, .overworldPair = 5 }, { .cell = {1, 0, 1}, .overworldPair = 5 } };
    active.selectors = { { .id = 1, .cell = {2, 2, 1}, .draftName = "Other" } };
    archived.layers[1][0][0] = tileTypeToChar(TileType::PortalEast);
    archived.layers[1][2][2] = tileTypeToChar(TileType::Player);
    archived.portals = { { .cell = {0, 0, 1}, .overworldPair = 5 } };
    archived.selectors = { { .id = 1, .cell = {2, 1, 1}, .draftId = "trail",
        .prerequisites = { {1, 1}, {9, 42} } } };
    map.archivedScreens = { { 7, archived } };
    store.saveOverworld("Old trail", map);
    CHECK(maker.loadDraft(store, "Old trail"));
    CHECK(maker.restoreOverworldScreen(7, {-1, 0}));
    CHECK(maker.status().find("existing Lorekeeper start") != std::string::npos);
    CHECK(maker.status().find("water layer") != std::string::npos);
    CHECK(maker.status().find("prerequisite") != std::string::npos);
    CHECK(maker.status().find("Connect") != std::string::npos);
    const auto* restored = maker.overworldDefinition(7);
    if (!restored) return;
    CHECK(restored->waterLayer == 2 && restored->layers.size() == 3);
    CHECK(tileAt(*restored, {2, 2, 1}) == TileType::Air);
    CHECK(restored->selectors.front().draftId == "trail");
    CHECK((restored->selectors.front().prerequisites == std::vector<Puzzle::SelectorRef>{{1, 1}}));
    CHECK(restored->portals.front().overworldPair == 0);
    CHECK(maker.overworldPortalPeers({0, 0, 1}).empty());
    CHECK(*maker.overworldDefinition(1) == active);
    CHECK(maker.buildOverworldPlaytestMap().has_value());
    CHECK(maker.undo() && maker.overworldDraft().archivedScreens.front().definition == archived);

    auto wrongSize = archived;
    wrongSize.layers[0].pop_back();
    maker.setRepositoryArchivedScreenIds({9});
    CHECK(!maker.restoreOverworldScreen({9, std::move(wrongSize)}, {1, 0}));
    CHECK((maker.archivedOverworldScreens() == std::vector<OverworldScreenId>{7, 9}));
    CHECK(!maker.overworldDefinition(9));
}

void testProblemsCheckPortalMetadataAndSelectorPrerequisites()
{
    TEST("makerProblemsCheckPortalMetadataAndSelectorPrerequisites");
    using Kind = MakerSession::ProblemKind;
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(4, 4));
    const auto original = *maker.overworldDefinition(1);
    const Vec3 sameColor { 0.31f, 0.4f, 0.2f };
    constexpr GridPosition3 start { 0, 0, 1 }, localPortal { 0, 1, 1 },
        coveredPortal { 1, 1, 1 }, unconfiguredPortal { 0, 2, 1 },
        legacySelector { 3, 3, 1 }, dependentSelector { 2, 3, 1 };
    auto west = original;
    west.layers[1][start.y][start.x] = tileTypeToChar(TileType::Player);
    west.layers[1][localPortal.y][localPortal.x] = tileTypeToChar(TileType::PortalWest);
    west.portals = { { .cell = localPortal, .color = sameColor } };
    west.selectors = { { .id = 1, .cell = legacySelector, .target = PuzzleId { 0 } } };
    auto east = original;
    east.layers[1][coveredPortal.y][coveredPortal.x] = tileTypeToChar(TileType::Rock);
    east.plates = { { .cell = coveredPortal, .tile = TileType::PortalNorth } };
    east.portals = { { .cell = coveredPortal, .color = sameColor } };
    east.layers[1][unconfiguredPortal.y][unconfiguredPortal.x] = tileTypeToChar(TileType::PortalEast);
    east.selectors = {
        { .id = 1, .cell = dependentSelector, .draftName = "Final Puzzle", .prerequisites = { { 1, 1 } } },
        { .id = 2, .cell = { 3, 3, 1 }, .draftName = "Final Puzzle" },
    };
    const OverworldDraftOverride fixture {
        .layout = OverworldLayout {
            .screenWidth = 4,
            .screenHeight = 4,
            .screens = { { .id = 1, .file = "screen1.scr" }, { .id = 2, .file = "screen2.scr", .slot = { 1, 0 } } },
        },
        .definitions = { { 1, west }, { 2, east } },
    };
    store.saveOverworld("Diagnostics", fixture);
    CHECK(maker.loadDraft(store, "Diagnostics"));
    maker.toggleFullOverworld();
    int checksOfFinal = 0;
    const auto problems = maker.problems([&](std::string_view draft) {
        if (draft == "Final Puzzle") ++checksOfFinal;
        return draft == "Final Puzzle";
    });
    CHECK(checksOfFinal == 1);
    CHECK(problems.size() == 5);
    const auto hasProblem = [&](Kind kind, OverworldScreenId screen, GridPosition3 cell, std::string_view detail) {
        return std::ranges::any_of(problems, [&](const auto& problem) {
            return problem.kind == kind && problem.screen == screen && problem.cell == cell &&
                problem.message.find(detail) != std::string::npos;
        });
    };
    CHECK(hasProblem(Kind::UnpairedPortal, 1, localPortal, "Connect"));
    CHECK(hasProblem(Kind::UnpairedPortal, 2, coveredPortal, "Connect"));
    CHECK(hasProblem(Kind::UnpairedPortal, 2, unconfiguredPortal, "Connect"));
    CHECK(hasProblem(Kind::BrokenPuzzleSelector, 1, legacySelector, "legacy"));
    CHECK(hasProblem(Kind::BrokenPuzzleSelector, 2, dependentSelector, "unlock"));
    CHECK(std::ranges::count(maker.problems([](std::string_view) { return false; }),
        Kind::BrokenPuzzleSelector, &MakerSession::Problem::kind) == 4);
    CHECK(maker.attachSelectorPuzzle(legacySelector, std::string("First Puzzle")));
    CHECK(std::ranges::count(maker.problems([](std::string_view) { return true; }),
        Kind::BrokenPuzzleSelector, &MakerSession::Problem::kind) == 0);
}

void testWiringProblemsStayOnTheirOverworldScreen()
{
    TEST("makerWiringProblemsStayOnTheirOverworldScreen");
    using Kind = MakerSession::ProblemKind;
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(4, 4));
    const auto original = *maker.overworldDefinition(1);
    constexpr GridPosition3 westGate { 1, 1, 1 }, eastGate { 2, 1, 1 },
        eastDriver { 2, 2, 1 }, eastUnused { 1, 2, 1 };
    constexpr Vec3 color { 0.31f, 0.4f, 0.2f };

    auto west = original;
    west.layers[1][0][0] = tileTypeToChar(TileType::Player);
    west.layers[1][westGate.y][westGate.x] = tileTypeToChar(TileType::Gate);
    west.gates = { { .cell = westGate, .color = color } };
    auto east = original;
    east.layers[1][eastUnused.y][eastUnused.x] = tileTypeToChar(TileType::Rock);
    east.plates = { { .cell = eastUnused, .tile = TileType::PressurePlate } };
    east.layers[1][eastDriver.y][eastDriver.x] = tileTypeToChar(TileType::ButtonNorth);
    east.layers[1][eastGate.y][eastGate.x] = tileTypeToChar(TileType::Gate);
    east.gates = { { .cell = eastGate, .pressurePlates = { eastDriver }, .color = color } };
    east.linkColors = { { .cell = eastUnused, .color = color }, { .cell = eastDriver, .color = color } };
    const OverworldDraftOverride fixture {
        .layout = OverworldLayout {
            .screenWidth = 4,
            .screenHeight = 4,
            .screens = { { .id = 1, .file = "screen1.scr" }, { .id = 2, .file = "screen2.scr", .slot = { 1, 0 } } },
        },
        .definitions = { { 1, west }, { 2, east } },
    };
    store.saveOverworld("Wiring diagnostics", fixture);
    CHECK(maker.loadDraft(store, "Wiring diagnostics"));
    CHECK(maker.currentScreenId() == 1);
    maker.toggleFullOverworld();
    const auto problems = maker.problems();
    const auto hasProblem = [&](Kind kind, OverworldScreenId screen, GridPosition3 cell) {
        return std::ranges::any_of(problems, [&](const auto& problem) {
            return problem.kind == kind && problem.screen == screen && problem.cell == cell;
        });
    };
    CHECK(problems.size() == 2);
    CHECK(hasProblem(Kind::UnwiredDevice, 1, westGate));
    CHECK(hasProblem(Kind::UnusedSignalSource, 2, eastUnused));

    // Imported definitions can explicitly reference a source across a seam.
    auto connected = fixture;
    const GridPosition3 acrossSeam { eastUnused.x + static_cast<int>(fixture.layout->screenWidth), eastUnused.y, eastUnused.z };
    connected.definitions.front().definition.gates.front().pressurePlates = { acrossSeam };
    store.saveOverworld("Imported cross-screen wire", connected);
    CHECK(maker.loadDraft(store, "Imported cross-screen wire"));
    const auto playtest = maker.buildOverworldPlaytestMap();
    const auto* gate = playtest ? playtest->board().gateAt(westGate) : nullptr;
    CHECK(gate && gate->pressurePlates == std::vector<GridPosition3> { acrossSeam });
    CHECK(maker.problems().empty());
}

void testStarterIsIndependent()
{
    TEST("makerStarterIsIndependent");
    MakerSession session;
    MakerSession another;
    CHECK(session.editor().documentWidth() == 10);
    CHECK(session.editor().documentHeight() == 8);
    CHECK(session.editor().documentDepth() == 2);
    CHECK(session.editor().loadedDocumentPath().empty());
    CHECK(session.editor().sourceCampaignRoot().empty());
    CHECK(session.editor().runtimeCampaignRoot().empty());
    CHECK(!session.editor().canUndo());
    CHECK(tileAt(session, { 1, 3, 1 }) == TileType::Rogue);
    CHECK(tileAt(session, { 7, 3, 1 }) == TileType::End);
    CHECK(session.editor().documentToPuzzle().width() == 10);

    CHECK(session.beginStroke({ 0, 0 }));
    CHECK(session.endStroke());
    CHECK(tileAt(session, { 0, 0, 1 }) == TileType::Wall);
    CHECK(tileAt(another, { 0, 0, 1 }) == TileType::Air);
}

void testStrokeClipsAndGroups()
{
    TEST("makerStrokeClipsAndGroups");
    MakerSession session;
    CHECK(!session.beginStroke({ -1, 0 }));
    CHECK(!session.strokeActive());
    CHECK(!session.previewCell({ 10, 0 }));
    CHECK(!session.previewCell({ 0, 8 }));
    CHECK(session.beginStroke({ 0, 6 }));
    CHECK(session.continueStroke(GridPosition { 3, 6 }));
    CHECK(!session.continueStroke(std::nullopt));
    CHECK(session.continueStroke(GridPosition { 8, 6 }));
    CHECK(session.endStroke());
    CHECK(!session.strokeActive());
    for (int x = 0; x <= 3; ++x) {
        CHECK(tileAt(session, { x, 6, 1 }) == TileType::Wall);
    }
    CHECK(tileAt(session, { 5, 6, 1 }) == TileType::Air);
    CHECK(tileAt(session, { 8, 6, 1 }) == TileType::Wall);
    CHECK(session.undo());
    CHECK(!session.editor().canUndo());
    CHECK(tileAt(session, { 3, 6, 1 }) == TileType::Air);
    CHECK(tileAt(session, { 8, 6, 1 }) == TileType::Air);
    CHECK(session.redo());
    CHECK(tileAt(session, { 3, 6, 1 }) == TileType::Wall);
    CHECK(tileAt(session, { 8, 6, 1 }) == TileType::Wall);
    CHECK(session.editor().documentWidth() == 10);
}

void testBrushAndLayerChanges()
{
    TEST("makerBrushAndLayerChanges");
    MakerSession session;
    session.selectTile(TileType::ConveyorUp);
    session.rotateTile();
    CHECK(session.editor().selectedTile() == TileType::ConveyorRight);
    CHECK(session.beginStroke({ 0, 5 }));
    session.stepLayer(-1);
    CHECK(!session.strokeActive());
    CHECK(session.previewCell({ 0, 5 }) == GridPosition3({ 0, 5, 0 }));
    CHECK(tileAt(session, { 0, 5, 1 }) == TileType::ConveyorRight);
    CHECK(tileAt(session, { 0, 5, 0 }) == TileType::Ground);
    session.setTool(MakerSession::Tool::Erase);
    CHECK(session.beginStroke({ 0, 5 }));
    CHECK(session.endStroke());
    CHECK(tileAt(session, { 0, 5, 0 }) == TileType::Air);
    CHECK(tileAt(session, { 0, 5, 1 }) == TileType::ConveyorRight);
    CHECK(session.undo());
    CHECK(tileAt(session, { 0, 5, 0 }) == TileType::Ground);
    session.selectTile(TileType::Wall);
    CHECK(session.tool() == MakerSession::Tool::Paint);
}

void testRectangleEditingAndClipboard()
{
    TEST("makerRectangleEditingAndClipboard");
    MakerSession maker;
    CHECK(maker.newDraft(7, 5));
    maker.selectTile(TileType::Wall);
    maker.rotateTile();
    const auto rotation = maker.editor().selectedTileQuarterTurns();
    CHECK(rotation != 0);
    CHECK(maker.selectArea({ 2, 2, 1 }, { 1, 1, 1 }));
    auto area = maker.selection();
    CHECK(area && area->min == (GridPosition3 { 1, 1, 1 }) && area->max == (GridPosition3 { 2, 2, 1 }));
    CHECK(!maker.canUndo());
    CHECK(maker.fillSelection());
    for (const auto cell : { GridPosition3 { 1, 1, 1 }, GridPosition3 { 2, 1, 1 },
             GridPosition3 { 1, 2, 1 }, GridPosition3 { 2, 2, 1 } }) {
        CHECK(tileAt(maker, cell) == TileType::Wall);
        CHECK(maker.editor().tileRotationQuarterTurns(cell) == rotation);
        CHECK(tileAt(maker, { cell.x, cell.y, 0 }) == TileType::Ground);
    }
    CHECK(maker.undo());
    CHECK(tileAt(maker, { 1, 1, 1 }) == TileType::Air);
    CHECK(tileAt(maker, { 2, 2, 1 }) == TileType::Air);
    CHECK(!maker.canUndo());
    CHECK(maker.redo());

    CHECK(maker.selectArea({ 2, 2, 1 }, { 2, 2, 1 }));
    CHECK(maker.clearSelectionTiles());
    maker.setTool(MakerSession::Tool::Paint);
    CHECK(maker.beginStroke({ 5, 2 }));
    CHECK(maker.endStroke());
    CHECK(tileAt(maker, { 5, 2, 1 }) == TileType::Wall);
    CHECK(maker.selectArea({ 1, 1, 1 }, { 2, 2, 1 }));
    CHECK(maker.copySelection());
    CHECK(maker.hasClipboard());
    auto footprint = maker.pastePreview({ 4, 1, 1 });
    CHECK(footprint && footprint->min == (GridPosition3 { 4, 1, 1 }) &&
        footprint->max == (GridPosition3 { 5, 2, 1 }));
    const auto beforePaste = maker.editor().documentDefinition();
    CHECK(!maker.pasteSelection({ 6, 1, 1 }));
    CHECK(maker.editor().documentDefinition() == beforePaste);
    CHECK(maker.pasteSelection({ 4, 1, 1 }));
    CHECK(tileAt(maker, { 4, 1, 1 }) == TileType::Wall);
    CHECK(tileAt(maker, { 5, 2, 1 }) == TileType::Air);
    CHECK(maker.editor().tileRotationQuarterTurns({ 4, 1, 1 }) == rotation);
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == beforePaste);

    CHECK(maker.selectArea({ 1, 1, 1 }, { 2, 2, 1 }));
    CHECK(maker.cutSelection());
    CHECK(tileAt(maker, { 1, 1, 1 }) == TileType::Air);
    CHECK(tileAt(maker, { 2, 1, 1 }) == TileType::Air);
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == beforePaste);
}

void testFloodFillKeepsBoundariesAndRollsBackInvalidBrush()
{
    TEST("makerFloodFillKeepsBoundariesAndRollsBackInvalidBrush");
    MakerSession maker;
    CHECK(maker.newDraft(5, 4));
    maker.selectTile(TileType::Wall);
    CHECK(maker.selectArea({ 2, 0, 1 }, { 2, 3, 1 }));
    CHECK(maker.fillSelection());
    maker.selectTile(TileType::Ground);
    maker.setTool(MakerSession::Tool::Paint);
    CHECK(maker.beginStroke({ 0, 0 }));
    CHECK(maker.endStroke());
    const auto before = maker.editor().documentDefinition();
    const auto beforeHistory = maker.editor().historyStats();
    maker.selectTile(TileType::Ladder);
    CHECK(!maker.floodFill({ 0, 1, 1 }));
    CHECK(maker.editor().documentDefinition() == before);
    CHECK(maker.editor().historyStats().undoRecords == beforeHistory.undoRecords);
    maker.selectTile(TileType::Rock);
    CHECK(maker.floodFill({ 0, 1, 1 }));
    for (int y = 0; y < 4; ++y) {
        CHECK(tileAt(maker, { 0, y, 1 }) == (y == 0 ? TileType::Ground : TileType::Rock));
        CHECK(tileAt(maker, { 1, y, 1 }) == TileType::Rock);
        CHECK(tileAt(maker, { 2, y, 1 }) == TileType::Wall);
        CHECK(tileAt(maker, { 3, y, 1 }) == TileType::Air);
        CHECK(tileAt(maker, { 4, y, 1 }) == TileType::Air);
    }
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == before);
}

void testAreaClipboardKeepsInternalDeviceWiring()
{
    TEST("makerAreaClipboardKeepsInternalDeviceWiring");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(8, 3));
    auto definition = maker.editor().documentDefinition();
    const GridPosition3 gate { 2, 1, 1 }, internalPlate { 1, 1, 1 }, outsidePlate { 0, 1, 1 };
    definition.layers[1][1][0] = tileTypeToChar(TileType::PressurePlate);
    definition.layers[1][1][1] = tileTypeToChar(TileType::PressurePlate);
    definition.layers[1][1][2] = tileTypeToChar(TileType::Gate);
    const std::vector<GridPosition3> originalSources { outsidePlate, internalPlate };
    definition.gates.push_back({ .cell = gate, .pressurePlates = originalSources, .startOpen = true });
    store.save("Signals", definition);
    CHECK(maker.loadDraft(store, "Signals"));
    CHECK(maker.selectArea(internalPlate, gate));
    CHECK(maker.copySelection());
    CHECK(maker.pasteSelection({ 5, 1, 1 }));
    const auto result = maker.editor().documentDefinition();
    CHECK(result.gates.size() == 2);
    if (result.gates.size() != 2) return;
    const GridPosition3 pastedGate { 6, 1, 1 }, pastedPlate { 5, 1, 1 };
    const auto cloned = std::ranges::find(result.gates, pastedGate, &Puzzle::Gate::cell);
    CHECK(cloned != result.gates.end());
    if (cloned == result.gates.end()) return;
    CHECK(cloned->pressurePlates == (std::vector { pastedPlate }));
    CHECK(cloned->startOpen);
    CHECK(maker.editor().linkSourcesForDevice(gate) == originalSources);
    CHECK(maker.undo());
    CHECK(tileAt(maker, pastedGate) == TileType::Air);
    CHECK(maker.editor().linkSourcesForDevice(gate) == originalSources);
}

void testOverworldClipboardAndSelectorCleanup()
{
    TEST("makerOverworldClipboardAndSelectorCleanup");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(5, 3));
    maker.stepLayer(-1);
    maker.selectTile(TileType::Ground);
    CHECK(maker.beginStroke({ 5, 1 }));
    CHECK(maker.continueStroke(GridPosition { 6, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.overworldLayout().screens.size() == 2);
    if (maker.overworldLayout().screens.size() != 2) return;
    const auto eastId = maker.overworldLayout().screens.back().id;

    constexpr GridPosition3 source { 3, 1, 1 }, dependent { 6, 1, 1 };
    maker.stepLayer(1);
    maker.selectPuzzleSelectorBrush();
    for (const auto cell : { source, dependent }) {
        CHECK(maker.beginStroke(cell, MakerSession::StrokeMode::Brush));
        CHECK(maker.endStroke());
    }
    CHECK(maker.attachSelectorPuzzle(source, std::string("Puzzle")));
    maker.setTool(MakerSession::Tool::ConnectSelectors);
    CHECK(maker.clickPuzzleSelectorConnection(source));
    CHECK(maker.clickPuzzleSelectorConnection(dependent));
    CHECK(maker.puzzleSelectorConnections().size() == 1);
    maker.setTool(MakerSession::Tool::SelectArea);
    CHECK(maker.selectArea(source, source));
    CHECK(maker.copySelection());
    CHECK(maker.clearSelectionTiles());
    CHECK(!maker.puzzleSelectorAt(source));
    CHECK(maker.puzzleSelectorConnections().empty());
    CHECK(maker.undo());
    CHECK(maker.puzzleSelectorConnections().size() == 1);

    CHECK(maker.selectOverworldScreen(eastId));
    CHECK(maker.hasClipboard());
    constexpr GridPosition3 paste { 0, 1, 1 };
    const auto* before = maker.puzzleSelectorAt({ 1, 1, 1 });
    CHECK(before);
    if (!before) return;
    const uint32_t existingId = before->id;
    CHECK(maker.pasteSelection(paste));
    const auto* copied = maker.puzzleSelectorAt(paste);
    CHECK(copied && copied->id != existingId && copied->draftName == "Puzzle");
    CHECK(maker.puzzleSelectorConnections().size() == 1);
    CHECK(maker.undo());
    CHECK(!maker.puzzleSelectorAt(paste));
    CHECK(maker.puzzleSelectorConnections().size() == 1);
}

void testShortcutStrokesUseThePickedLayerAndStayUndoable()
{
    TEST("makerShortcutStrokesUseThePickedLayerAndStayUndoable");
    using Mode = MakerSession::StrokeMode;
    MakerSession session;
    session.setTool(MakerSession::Tool::Connect);
    CHECK(session.previewCell({ 3, 3, 0 }, Mode::Delete) == (GridPosition3 { 3, 3, 1 }));
    CHECK(session.beginStroke({ 3, 3, 0 }, Mode::Delete));
    CHECK(session.strokeMode() == Mode::Delete);
    CHECK(session.endStroke());
    CHECK(tileAt(session, { 3, 3, 1 }) == TileType::Air);
    CHECK(tileAt(session, { 3, 3, 0 }) == TileType::Ground);
    CHECK(session.tool() == MakerSession::Tool::Connect);
    CHECK(session.undo());
    CHECK(tileAt(session, { 3, 3, 1 }) == TileType::Rock);

    session.stepLayer(-1);
    session.toggleLayerLock();
    CHECK(session.editor().layerLocked());
    CHECK(session.previewCell({ 3, 3, 1 }, Mode::Delete) == (GridPosition3 { 3, 3, 0 }));
    session.toggleLayerLock();
    CHECK(!session.editor().layerLocked());
    session.stepLayer(1);
    session.selectTile(TileType::Wall);
    CHECK(!session.beginStroke({ 0, 6, 2 }, Mode::Replace));
    CHECK(session.beginStroke({ 0, 6, 0 }, Mode::Replace));
    CHECK(session.continueStroke(GridPosition3 { 3, 7, 0 }, true));
    CHECK(session.endStroke());
    for (int x = 0; x <= 3; ++x) {
        CHECK(tileAt(session, { x, 6, 0 }) == TileType::Wall);
        CHECK(tileAt(session, { x, 6, 1 }) == TileType::Air);
        CHECK(tileAt(session, { x, 7, 0 }) == TileType::Ground);
    }
    CHECK(session.undo());
    CHECK(tileAt(session, { 0, 6, 0 }) == TileType::Ground);
    CHECK(tileAt(session, { 3, 6, 0 }) == TileType::Ground);
}

void testShortcutMoveValidatesBoundsAndCancelsWithoutChangingDraft()
{
    TEST("makerShortcutMoveValidatesBoundsAndCancelsWithoutChangingDraft");
    MakerSession session;
    session.setTool(MakerSession::Tool::Connect);
    const GridPosition3 source { 3, 3, 1 };
    const GridPosition3 destination { 2, 3, 1 };
    CHECK(session.moveCell({ 3, 3, 0 }));
    CHECK(session.editor().pendingMove().has_value());
    CHECK(session.moveTarget({ 2, 3, 0 }) == destination);
    CHECK(!session.moveCell({ 4, 2, 1 }));
    CHECK(!session.moveCell({ -1, 3, 0 }));
    CHECK(!session.hasUnsavedChanges());
    CHECK(session.editor().documentDepth() == 2);
    session.cancelMove();
    CHECK(!session.editor().pendingMove());
    CHECK(!session.editor().canUndo());
    CHECK(tileAt(session, source) == TileType::Rock);

    CHECK(session.moveCell(source));
    CHECK(session.moveCell({ 2, 3, 0 }));
    CHECK(!session.editor().pendingMove());
    CHECK(session.tool() == MakerSession::Tool::Connect);
    CHECK(session.hasUnsavedChanges());
    CHECK(tileAt(session, source) == TileType::Air);
    CHECK(tileAt(session, destination) == TileType::Rock);
    CHECK(session.undo());
    CHECK(!session.hasUnsavedChanges());
    CHECK(tileAt(session, source) == TileType::Rock);
    CHECK(tileAt(session, destination) == TileType::Air);
    CHECK(!session.editor().canUndo());
}

void testShortcutEyedropperAndRecentTileSelection()
{
    TEST("makerShortcutEyedropperAndRecentTileSelection");
    MakerSession session;
    session.selectTile(TileType::Wall);
    session.rotateTile();
    CHECK(session.beginStroke({ 0, 4 }));
    CHECK(session.endStroke());
    session.selectTile(TileType::Rock);
    session.setTool(MakerSession::Tool::Erase);
    CHECK(session.pickTile({ 0, 4, 0 }));
    CHECK(session.tool() == MakerSession::Tool::Paint);
    CHECK(session.editor().selectedTile() == TileType::Wall);
    CHECK(session.editor().selectedTileQuarterTurns() == 1);
    CHECK(session.selectRecentTile(1));
    CHECK(session.editor().selectedTile() == TileType::Wall);
    CHECK(session.editor().selectedTileQuarterTurns() == 1);
    CHECK(session.selectRecentTile(0));
    CHECK(session.editor().selectedTile() == TileType::Rock);
    CHECK(!session.selectRecentTile(PuzzleEditor::recentTileCapacity));
    CHECK(session.undo());
    CHECK(!session.hasUnsavedChanges());
    CHECK(!session.editor().canUndo());
}

void testEraseVisitsCoveredCellOnce()
{
    TEST("makerEraseVisitsCoveredCellOnce");
    MakerSession session;
    session.selectTile(TileType::PressurePlate);
    CHECK(session.beginStroke({ 8, 5 }));
    CHECK(session.endStroke());
    session.selectTile(TileType::Rock);
    CHECK(session.beginStroke({ 8, 5 }));
    CHECK(session.endStroke());
    CHECK(tileAt(session, { 8, 5, 1 }) == TileType::Rock);
    session.setTool(MakerSession::Tool::Erase);
    CHECK(session.beginStroke({ 8, 5 }));
    CHECK(!session.continueStroke(std::nullopt));
    CHECK(!session.continueStroke(GridPosition { 8, 5 }));
    CHECK(session.endStroke());
    CHECK(tileAt(session, { 8, 5, 1 }) == TileType::PressurePlate);
    CHECK(session.beginStroke({ 8, 5 }));
    CHECK(session.endStroke());
    CHECK(tileAt(session, { 8, 5, 1 }) == TileType::Air);
}

void testRejectedPaintReportsPlacementRule()
{
    TEST("makerRejectedPaintReportsPlacementRule");
    MakerSession session;
    CHECK(session.status().empty());
    session.selectTile(TileType::StreamUp);
    CHECK(session.beginStroke({ 0, 5 }));
    CHECK(!session.endStroke());
    CHECK(session.status() == "Water streams must be placed on existing water.");
    CHECK(!session.editor().canUndo());

    session.selectTile(TileType::Wall);
    CHECK(session.status().empty());
    CHECK(session.beginStroke({ 0, 5 }));
    CHECK(session.endStroke());
    CHECK(session.status().empty());
    CHECK(session.beginStroke({ 0, 5 }));
    CHECK(!session.endStroke());
    CHECK(session.status().empty());
}

void testPlacementHintsMatchPainting()
{
    TEST("makerPlacementHintsMatchPainting");
    MakerSession maker;
    const GridPosition cell { 0, 5 };
    const auto checkRejected = [&](TileType tile) {
        maker.selectTile(tile);
        const auto target = maker.previewCell(cell);
        CHECK(target.has_value());
        const auto before = maker.editor().documentDefinition();
        const std::string_view hint = maker.editor().tilePlacementError(*target, tile);
        CHECK(!hint.empty());
        CHECK(maker.editor().documentDefinition() == before);
        CHECK(maker.beginStroke(cell));
        CHECK(!maker.endStroke());
        CHECK(maker.status() == hint);
        CHECK(!maker.editor().canUndo());
    };
    checkRejected(TileType::StreamUp);
    checkRejected(TileType::LilyPad);
    checkRejected(TileType::Ladder);
    checkRejected(TileType::Minecart);

    const auto paint = [&](TileType tile) {
        maker.selectTile(tile);
        CHECK(maker.editor().tilePlacementError(*maker.previewCell(cell), tile).empty());
        CHECK(maker.beginStroke(cell));
        CHECK(maker.endStroke());
    };
    paint(TileType::RailStopNorthSouth);
    paint(TileType::Minecart);
    CHECK(maker.editor().documentPlateAt(*maker.previewCell(cell)) == TileType::RailStopNorthSouth);

    maker.stepLayer(-1);
    paint(TileType::Ladder);
    paint(TileType::Water);
    paint(TileType::StreamRight);
    CHECK(!maker.editor().tilePlacementError({ cell.x, cell.y, 1 }, TileType::LilyPad).empty());
    maker.stepLayer(1);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke(cell));
    CHECK(maker.endStroke());
    CHECK(maker.beginStroke(cell));
    CHECK(maker.endStroke());
    paint(TileType::LilyPad);
}

void testPlayableFenceBrush()
{
    TEST("makerPlayableFenceBrush");
    MakerSession maker;
    const GridPosition3 start { 1, 3, 1 };
    const auto original = maker.editor().documentLayers();
    maker.selectTile(TileType::FenceNorth);
    CHECK(maker.beginStroke({ 1, 3 }));
    CHECK(maker.continueStroke(GridPosition { 3, 3 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().fences().size() == 3);
    CHECK(maker.editor().documentLayers() == original);
    CHECK(maker.undo());
    CHECK(maker.editor().fences().empty());
    CHECK(maker.redo());
    maker.rotateTile();
    CHECK(maker.beginStroke({ 1, 3 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().fences().size() == 4);
    const auto puzzle = maker.buildPlaytestPuzzle();
    CHECK(puzzle.has_value());
    if (!puzzle) return;
    CHECK(puzzle->playerStart() == start);
    CHECK(puzzle->hasFenceBetween(start, { 1, 2, 1 }));
    CHECK(puzzle->hasFenceBetween(start, { 2, 3, 1 }));
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 1, 3 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().fences().size() == 3);
    CHECK(maker.editor().documentLayers() == original);

    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    CHECK(maker.saveDraft(store, "Fenced") == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.loadDraft(store, "Fenced"));
    CHECK(loaded.editor().fences() == maker.editor().fences());
    CHECK(loaded.newDraft(3, 2));
    loaded.selectTile(TileType::FenceEast);
    CHECK(loaded.beginStroke({ 2, 0 }));
    CHECK(loaded.endStroke());
    CHECK(loaded.layerLoss().tiles == 1);
    CHECK(!loaded.deleteLayer(false));
    CHECK(loaded.resizeTileLossCount(2, 2) == 3); // Two ground blocks and the fence.

    TEST("painting from opposite sides of an overworld seam edits one fence");
    CHECK(maker.newOverworldDraft(6, 4));
    maker.selectTile(TileType::FenceEast);
    CHECK(maker.beginStroke({ 5, 2 }) && maker.endStroke());
    maker.selectTile(TileType::FenceWest);
    CHECK(maker.beginStroke({ 6, 2 }) && !maker.endStroke());
    CHECK(maker.overworldLayout().screens.size() == 1);
    CHECK(maker.beginStroke({ 6, 1 }) && maker.endStroke());
    CHECK(maker.overworldLayout().screens.size() == 2);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 6, 2 }) && maker.endStroke());
    CHECK(maker.editor().fences().empty());
    CHECK(maker.undo() && maker.editor().fences().size() == 1);
}

void testPlaytestSnapshotsUnsavedDraft()
{
    TEST("makerPlaytestSnapshotsUnsavedDraft");
    MakerSession session;
    CHECK(session.beginStroke({ 0, 5 }));
    CHECK(session.continueStroke(GridPosition { 1, 5 }));
    const auto first = session.buildPlaytestPuzzle();
    CHECK(first.has_value());
    CHECK(!session.strokeActive());
    CHECK(session.editor().historyStats().undoRecords == 1);
    CHECK(session.editor().loadedDocumentPath().empty());
    if (first) {
        CHECK(first->tileAt({ 0, 5, 1 }) == TileType::Wall);
        CHECK(first->tileAt({ 1, 5, 1 }) == TileType::Wall);
    }

    CHECK(session.beginStroke({ 4, 5 }));
    CHECK(session.endStroke());
    CHECK(session.undo());
    session.selectTile(TileType::ConveyorUp);
    session.rotateTile();
    session.stepLayer(-1);
    const auto second = session.buildPlaytestPuzzle();
    CHECK(second.has_value());
    if (second) {
        CHECK(second->tileAt({ 0, 5, 1 }) == TileType::Wall);
        CHECK(second->tileAt({ 4, 5, 1 }) == TileType::Air);
    }
    CHECK(session.editor().activeLayer() == 0);
    CHECK(session.editor().selectedTile() == TileType::ConveyorRight);
    CHECK(session.editor().historyStats().undoRecords == 1);
    CHECK(session.editor().historyStats().redoRecords == 1);
    CHECK(session.redo());
    CHECK(tileAt(session, { 4, 5, 1 }) == TileType::Wall);
    CHECK(session.undo());
    CHECK(session.undo());
    CHECK(tileAt(session, { 0, 5, 1 }) == TileType::Air);
    if (first) {
        CHECK(first->tileAt({ 0, 5, 1 }) == TileType::Wall);
    }
}

void testPlaytestSolveKeepsEditorHistory()
{
    TEST("makerPlaytestSolveKeepsEditorHistory");
    MakerSession maker;
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 7, 3 }));
    CHECK(maker.endStroke());
    maker.selectTile(TileType::End);
    CHECK(maker.beginStroke({ 1, 4 }));
    CHECK(maker.endStroke());
    const auto puzzleBoard = maker.buildPlaytestPuzzle();
    CHECK(puzzleBoard.has_value());
    if (!puzzleBoard) return;

    GameplaySession playtest;
    playtest.reset(*puzzleBoard);
    GameplayPresentation presentation;
    presentation.resetEntities(playtest.state());
    const auto solve = GameplayLoop::update(*puzzleBoard, playtest, presentation,
        { .down = { .pressed = true } }, 1.0f, true);
    CHECK(solve.draftSolved);
    CHECK(!solve.puzzleSolved);
    CHECK(playtest.state().players.front().cell == GridPosition3({ 1, 4, 1 }));
    CHECK(tileAt(maker, { 1, 3, 1 }) == TileType::Rogue);
    CHECK(tileAt(maker, { 1, 4, 1 }) == TileType::End);
    CHECK(maker.editor().historyStats().undoRecords == 2);

    const auto replay = maker.buildPlaytestPuzzle();
    CHECK(replay.has_value());
    if (replay) {
        playtest.reset(*replay);
        CHECK(playtest.state().players.front().cell == GridPosition3({ 1, 3, 1 }));
        CHECK(playtest.undoCount() == 0);
    }
    CHECK(maker.undo());
    CHECK(tileAt(maker, { 1, 4, 1 }) == TileType::Air);
    CHECK(maker.redo());
    CHECK(tileAt(maker, { 1, 4, 1 }) == TileType::End);
}

void testPlaytestReportsInvalidDraft()
{
    TEST("makerPlaytestReportsInvalidDraft");
    MakerSession session;
    session.setTool(MakerSession::Tool::Erase);
    CHECK(session.beginStroke({ 1, 3 }));
    CHECK(!session.buildPlaytestPuzzle());
    CHECK(!session.strokeActive());
    CHECK(session.status().find("missing a hero start tile") != std::string_view::npos);
    CHECK(tileAt(session, { 1, 3, 1 }) == TileType::Air);
    CHECK(session.tool() == MakerSession::Tool::Erase);
    CHECK(session.undo());
    CHECK(session.buildPlaytestPuzzle().has_value());
    CHECK(session.status().empty());
    CHECK(session.editor().canRedo());

    // A creator can test traversal before putting an End on the board.
    CHECK(session.beginStroke({ 7, 3 }));
    const auto unfinished = session.buildPlaytestPuzzle();
    CHECK(unfinished.has_value());
    if (unfinished) {
        CHECK(unfinished->ends().empty());
    }
}

void testMakerPuzzleTiles()
{
    TEST("makerPuzzleTiles");
    // A draft can lack a hero and still contain covered and metadata-only tiles.
    Puzzle::Definition draft {
        .layers = { { ".. " }, { "R <" } },
        .waterLayer = 0,
        .plates = { { { 0, 0, 1 }, TileType::PressurePlate } },
        .fences = { { { 0, 0, 1 }, TileType::FenceEast } },
    };
    draft.layers[1][0][1] = tileTypeToChar(TileType::BeamEmitterRedWest);
    const auto saved = Puzzle::parseDefinition(Puzzle::serializeDefinition(draft), "tile filter");
    const auto used = makerPuzzleTiles(saved);
    constexpr std::array expected {
        TileType::Ground, TileType::Water, TileType::Rock, TileType::PressurePlate,
        TileType::FenceNorth, TileType::BeamEmitterRedNorth, TileType::ConveyorUp,
    };
    CHECK(used.count() == expected.size());
    for (auto tile : expected) CHECK(used.test(static_cast<std::size_t>(tile)));

    Puzzle::Definition legacy { .layers = { { "C " } } };
    const auto defaultStart = makerPuzzleTiles(legacy);
    CHECK(defaultStart.count() == 1 && defaultStart.test(static_cast<std::size_t>(TileType::Rogue)));
    legacy.character = CharacterType::Witch;
    const auto witchStart = makerPuzzleTiles(legacy);
    CHECK(witchStart.count() == 1 && witchStart.test(static_cast<std::size_t>(TileType::Witch)));
    legacy.layers[0][0] = "  ";
    CHECK(makerPuzzleTiles(legacy).none());
}

void testSaveAndLoadIncompleteDraft()
{
    TEST("makerSaveAndLoadIncompleteDraft");
    TemporaryDraftDirectory directory;
    {
        MakerSession maker;
        MakerDraftStore store(directory.root);
        CHECK(maker.draftName().empty());
        CHECK(!maker.hasUnsavedChanges());
        maker.selectTile(TileType::PressurePlate);
        CHECK(maker.beginStroke({ 8, 5 }));
        CHECK(maker.endStroke());
        maker.selectTile(TileType::Rock);
        CHECK(maker.beginStroke({ 8, 5 }));
        CHECK(maker.endStroke());

        maker.setTool(MakerSession::Tool::Erase);
        CHECK(maker.beginStroke({ 1, 3 }));
        CHECK(maker.hasUnsavedChanges());
        CHECK(maker.saveDraft(store, "Unfinished") == MakerSession::SaveDraftResult::Saved);
        CHECK(!maker.strokeActive());
        CHECK(!maker.hasUnsavedChanges());
        CHECK(maker.draftName() == "Unfinished");
        CHECK(maker.editor().historyStats().undoRecords == 3);
        CHECK(maker.undo());
        CHECK(maker.hasUnsavedChanges());
        CHECK(maker.redo());
        CHECK(!maker.hasUnsavedChanges());
    }

    MakerSession reopened;
    MakerDraftStore store(directory.root);
    CHECK(reopened.beginStroke({ 2, 5 }));
    CHECK(reopened.endStroke());
    CHECK(reopened.beginStroke({ 3, 5 }));
    CHECK(reopened.endStroke());
    CHECK(reopened.undo());
    CHECK(!reopened.loadDraft(store, "Missing"));
    CHECK(reopened.draftName().empty());
    CHECK(reopened.hasUnsavedChanges());
    CHECK(reopened.editor().canUndo());
    CHECK(reopened.editor().canRedo());
    CHECK(tileAt(reopened, { 2, 5, 1 }) == TileType::Wall);

    CHECK(reopened.loadDraft(store, "Unfinished"));
    CHECK(reopened.draftName() == "Unfinished");
    CHECK(!reopened.hasUnsavedChanges());
    CHECK(!reopened.editor().canUndo());
    CHECK(!reopened.editor().canRedo());
    CHECK(reopened.editor().loadedDocumentPath().empty());
    CHECK(reopened.editor().activeLayer() == 1);
    CHECK(tileAt(reopened, { 1, 3, 1 }) == TileType::Air);
    CHECK(tileAt(reopened, { 2, 5, 1 }) == TileType::Air);
    CHECK(tileAt(reopened, { 8, 5, 1 }) == TileType::Rock);
    CHECK(reopened.editor().documentPlateAt({ 8, 5, 1 }) == TileType::PressurePlate);
    CHECK(!reopened.buildPlaytestPuzzle());
}

void testRecoverDraftsKeepsSavedIdentityAndActiveScreen()
{
    TEST("makerRecoverDraftsKeepsSavedIdentityAndActiveScreen");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession puzzle;
    CHECK(puzzle.saveDraft(store, "Original") == MakerSession::SaveDraftResult::Saved);
    const auto savedId = puzzle.draftId();
    CHECK(savedId.has_value());
    if (!savedId) return;

    const auto savedRevision = puzzle.editRevision();
    CHECK(puzzle.beginStroke({ 1, 5 }));
    CHECK(puzzle.endStroke());
    CHECK(puzzle.editRevision() > savedRevision);
    auto autosave = puzzle.recoverySnapshot();
    CHECK(autosave.kind() == MakerRecoveryKind::Puzzle && autosave.draftId == savedId);
    CHECK(store.renamePuzzle(*savedId, "Renamed").id == *savedId);

    MakerSession recoveredPuzzle;
    CHECK(recoveredPuzzle.restoreRecovery(std::move(autosave)));
    CHECK(recoveredPuzzle.hasUnsavedChanges() && recoveredPuzzle.draftId() == savedId);
    CHECK(tileAt(recoveredPuzzle, { 1, 5, 1 }) == TileType::Wall);
    CHECK(recoveredPuzzle.beginStroke({ 2, 5 }));
    CHECK(recoveredPuzzle.endStroke());
    CHECK(recoveredPuzzle.undo() && recoveredPuzzle.hasUnsavedChanges());
    CHECK(recoveredPuzzle.saveDraft(store, recoveredPuzzle.draftName(), true) == MakerSession::SaveDraftResult::Saved);
    CHECK(!recoveredPuzzle.hasUnsavedChanges() && recoveredPuzzle.draftName() == "Renamed");
    CHECK(recoveredPuzzle.draftId() == savedId);
    CHECK(store.list() == std::vector<std::string> { "Renamed" });

    MakerSession overworld;
    CHECK(overworld.newOverworldDraft(3, 3));
    overworld.stepLayer(-1);
    overworld.selectTile(TileType::Ground);
    CHECK(overworld.beginStroke({ 3, 1 }));
    CHECK(overworld.endStroke());
    const auto east = overworld.overworldLayout().screens.back().id;
    CHECK(east != overworld.currentScreenId());
    CHECK(overworld.selectOverworldScreen(east));
    auto worldAutosave = overworld.recoverySnapshot();
    CHECK(worldAutosave.kind() == MakerRecoveryKind::Overworld && worldAutosave.activeScreen == east);
    // Each session restores only its own kind of autosave, and a refusal
    // leaves it as it was.
    const auto puzzleRevision = recoveredPuzzle.editRevision();
    CHECK(!recoveredPuzzle.restoreRecovery(worldAutosave));
    CHECK(!recoveredPuzzle.overworld() && recoveredPuzzle.draftId() == savedId);
    CHECK(recoveredPuzzle.editRevision() == puzzleRevision);
    CHECK(tileAt(recoveredPuzzle, { 1, 5, 1 }) == TileType::Wall);
    CHECK(recoveredPuzzle.status() == "Open Overworld Maker to recover this draft.");
    const auto overworldRevision = overworld.editRevision();
    CHECK(!overworld.restoreRecovery(recoveredPuzzle.recoverySnapshot()));
    CHECK(overworld.overworld() && overworld.currentScreenId() == east);
    CHECK(overworld.editRevision() == overworldRevision);
    CHECK(overworld.status() == "Open Puzzle Maker to recover this draft.");

    MakerSession recoveredOverworld;
    CHECK(recoveredOverworld.newOverworldDraft(3, 3));
    CHECK(recoveredOverworld.restoreRecovery(std::move(worldAutosave)));
    CHECK(recoveredOverworld.hasUnsavedChanges() && recoveredOverworld.currentScreenId() == east);
    CHECK(recoveredOverworld.overworldLayout().screens.size() == 2);
    CHECK(tileAt(recoveredOverworld, { 0, 1, 0 }) == TileType::Ground);
}

void testDeletingSavedDraftKeepsTheWorkingBoard()
{
    TEST("deletingSavedDraftKeepsTheWorkingBoard");
    const TemporaryDraftDirectory paths;
    const MakerDraftStore store(paths.root);
    MakerSession maker;
    CHECK(maker.saveDraft(store, "Sketch") == MakerSession::SaveDraftResult::Saved);
    const auto originalId = maker.draftId();
    CHECK(originalId.has_value());
    if (!originalId) return;

    constexpr GridPosition3 edit { 0, 0, 1 };
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke(edit, MakerSession::StrokeMode::Brush));
    CHECK(maker.endStroke());
    store.deletePuzzle(*originalId);
    maker.detachDeletedDraft("Sketch", originalId);
    CHECK(maker.draftName().empty() && !maker.draftId() && maker.hasUnsavedChanges());
    CHECK(tileAt(maker, edit) == TileType::Wall);
    CHECK(maker.undo() && maker.hasUnsavedChanges());
    CHECK(maker.redo() && tileAt(maker, edit) == TileType::Wall);
    CHECK(!maker.recoverySnapshot().draftId);
    CHECK(maker.saveDraft(store, "Sketch") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.draftId() != originalId);

    MakerSession world;
    CHECK(world.newOverworldDraft(9, 7));
    CHECK(world.saveDraft(store, "Region") == MakerSession::SaveDraftResult::Saved);
    world.selectTile(TileType::Wall);
    CHECK(world.beginStroke(edit, MakerSession::StrokeMode::Brush));
    CHECK(world.endStroke());
    const auto edited = world.editor().documentDefinition();
    store.renameOverworld("Region", "Trail");
    world.updateSavedOverworldName("Region", "Trail");
    CHECK(world.draftName() == "Trail" && world.hasUnsavedChanges() && world.canUndo());
    CHECK(world.recoverySnapshot().draftName == "Trail");
    store.deleteOverworld("Trail");
    world.detachDeletedDraft("Trail", std::nullopt);
    CHECK(world.draftName().empty() && world.hasUnsavedChanges() && world.canUndo());
    CHECK(world.editor().documentDefinition() == edited);
    CHECK(world.recoverySnapshot().draftName.empty());
}

void testBoardCameraAnglesFollowTheDraft()
{
    TEST("makerBoardCameraAnglesFollowTheDraft");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    constexpr CameraAngles angles { .pitchDegrees = 42.5f, .yawDegrees = -110.0f };
    CHECK(!maker.editor().cameraAngles());
    CHECK(!maker.setCameraAngles(std::nullopt));
    CHECK(!maker.setCameraAngles(CameraAngles { .pitchDegrees = 90.0f }));
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.editor().historyStats().undoRecords == 0);

    CHECK(maker.setCameraAngles(angles));
    CHECK(!maker.setCameraAngles(angles));
    CHECK(maker.editor().cameraAngles() == angles);
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.editor().historyStats().undoRecords == 1);
    CHECK(maker.undo());
    CHECK(!maker.editor().cameraAngles());
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(maker.editor().cameraAngles() == angles);

    CHECK(maker.resizeDraft(12, 9));
    CHECK(maker.editor().cameraAngles() == angles);
    CHECK(maker.saveDraft(store, "Custom Camera") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.setCameraAngles(std::nullopt));
    CHECK(!maker.editor().cameraAngles());
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.undo());
    CHECK(maker.editor().cameraAngles() == angles);
    CHECK(!maker.hasUnsavedChanges());

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Custom Camera"));
    CHECK(reopened.editor().cameraAngles() == angles);
    const auto playtest = reopened.buildPlaytestPuzzle();
    CHECK(playtest.has_value());
    if (playtest) {
        CHECK(playtest->cameraAngles() == angles);
    }
    CHECK(reopened.newDraft(7, 3));
    CHECK(!reopened.editor().cameraAngles());
}

void testMakerLightingFollowsTheDraft()
{
    TEST("makerLightingFollowsTheDraft");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    const BoardLighting overcast { 36.0f, 60.0f, LightingMood::Overcast,
        NamedLightingMood { "River fog", { .atmosphereColor = { 0.20f, 0.43f, 0.30f } } } };
    CHECK(!maker.setLighting(BoardLighting { .sunTiltDegrees = 95.0f }));
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.setLighting(overcast));
    CHECK(!maker.setLighting(overcast));
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.undo());
    CHECK(!maker.editor().lighting());
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(maker.saveDraft(store, "Cloudy") == MakerSession::SaveDraftResult::Saved);

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Cloudy"));
    CHECK(reopened.editor().lighting() == overcast);
    const auto puzzleBoard = reopened.buildPlaytestPuzzle();
    CHECK(puzzleBoard && puzzleBoard->lighting() == overcast);
    MoodLibrary library(directory.root / "moods.json");
    auto updated = overcast;
    updated.customMood->palette.skyTint = { 0.5f, 1.3f, 0.8f };
    CHECK(library.save(*updated.customMood));
    CHECK(reopened.saveDraft(store, "Cloudy", true, &library) == MakerSession::SaveDraftResult::Saved);
    CHECK(store.load("Cloudy").lighting == updated);
    CHECK(reopened.editor().lighting() == updated);
    CHECK(reopened.newDraft(7, 3));
    CHECK(!reopened.editor().lighting());
}

void testMakerWeatherFollowsTheDraft()
{
    TEST("makerWeatherFollowsTheDraft");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    const auto snow = BoardWeather::standard(WeatherKind::Snow);
    auto broken = snow;
    broken.intensity = 2.0f;
    CHECK(!maker.setWeather(broken) && !maker.hasUnsavedChanges());
    CHECK(maker.setWeather(snow) && !maker.setWeather(snow));
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.undo() && !maker.editor().weather() && !maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(maker.saveDraft(store, "Snowed in") == MakerSession::SaveDraftResult::Saved);

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Snowed in"));
    CHECK(reopened.editor().weather() == snow);
    const auto played = reopened.buildPlaytestPuzzle();
    CHECK(played && played->weather() == snow);
    CHECK(reopened.setWeather(std::nullopt) && !reopened.editor().weather());
    CHECK(reopened.newDraft(7, 3) && !reopened.editor().weather());
}

void testMakerWaterLookFollowsTheDraft()
{
    TEST("makerWaterLookFollowsTheDraft");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    const BoardWater lagoon { { 0.02f, 0.42f, 0.5f }, 0.6f, 0.25f };
    CHECK(!maker.setWaterLook(BoardWater { .clarity = 1.5f }));
    CHECK(!maker.setWaterLook(BoardWater { { 2.0f, 0.0f, 0.0f }, 0.5f }));
    CHECK(!maker.setWaterLook(BoardWater { { 0.1f, 0.1f, 0.1f }, 0.5f, -0.1f }));
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.setWaterLook(lagoon));
    CHECK(!maker.setWaterLook(lagoon));
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.undo() && !maker.editor().waterLook() && !maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(maker.saveDraft(store, "Lagoon") == MakerSession::SaveDraftResult::Saved);

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Lagoon"));
    CHECK(reopened.editor().waterLook() == lagoon);
    const auto puzzleBoard = reopened.buildPlaytestPuzzle();
    CHECK(puzzleBoard && puzzleBoard->waterLook() == lagoon);
    CHECK(reopened.newDraft(7, 3));
    CHECK(!reopened.editor().waterLook());
}

void testMakerZoomFollowsTheDraft()
{
    TEST("makerZoomFollowsTheDraft");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    const BoardZoom close { .cell = { 1, 1, 0 }, .width = 5, .height = 3, .depth = 2, .scale = 1.5f };
    CHECK(!maker.setZoom(BoardZoom { .depth = 0 }));
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.setZoom(close));
    CHECK(!maker.setZoom(close));
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.undo() && !maker.editor().zoom() && !maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(maker.saveDraft(store, "Close") == MakerSession::SaveDraftResult::Saved);

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Close"));
    CHECK(reopened.editor().zoom() == close);
    const auto puzzleBoard = reopened.buildPlaytestPuzzle();
    CHECK(puzzleBoard && puzzleBoard->framedBox() == close);
    CHECK(reopened.newDraft(7, 3));
    CHECK(!reopened.editor().zoom());
}

void testMakerGroundMapsAndMaskStrokes()
{
    TEST("makerGroundMapsAndMaskStrokes");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.addGroundSplat());
    CHECK(maker.addGroundSplat());
    const auto maps = maker.editor().groundSplats();
    CHECK(maps.size() == 2 && maps[0].name != maps[1].name && maps[0].color != maps[1].color);
    CHECK(!maker.removeGroundSplat(0));
    maker.setGroundAssignmentPainting(true);
    CHECK(maker.editor().showGroundAssignmentColors());
    maker.selectLayer(0);
    CHECK(maker.beginStroke({ 0, 0 }));
    CHECK(maker.continueStroke(GridPosition { 3, 0 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().groundPaint().size() == 4);
    CHECK(maker.undo() && maker.editor().groundPaint().empty());
    CHECK(maker.redo() && maker.editor().groundPaint().size() == 4);
    auto edited = maps[1];
    edited.name = "Pond mud";
    edited.texture2 = "Mud";
    CHECK(maker.updateGroundSplat(1, edited));
    for (const auto& assignment : maker.editor().groundPaint()) CHECK(assignment.splat == edited.name);
    maker.setGroundAssignmentPainting(false);
    maker.setShowGroundAssignmentColors(false);
    const SplatCanvas::Brush brush { .radiusTiles = 0.35f, .hardness = 1, .opacity = 1,
        .color = SplatCanvas::BrushColor::Layer3 };
    CHECK(maker.beginGroundMaskStroke({0.5f, 0.5f}, brush, {}));
    CHECK(maker.continueGroundMaskStroke(Vec2{3.5f, 0.5f}));
    CHECK(!maker.continueGroundMaskStroke(Vec2{3.5f, 0.5f}));
    CHECK(maker.groundMaskTargets().size() == 1);
    const auto preview = maker.groundMaskTargets().front().mask;
    CHECK(maker.editor().groundSplats()[1].paintedMask == edited.paintedMask);
    CHECK(maker.endStroke());
    CHECK(maker.editor().groundSplats()[1].paintedMask.sharesImage(preview));
    const auto painted = SplatCanvas::fromImage(preview.image());
    for (uint32_t x = 16; x <= 112; ++x) CHECK(painted->weightAt(x, 16, 3) == 255);
    CHECK(maker.undo() && maker.editor().groundSplats()[1].paintedMask == edited.paintedMask);
    CHECK(maker.redo() && maker.editor().groundSplats()[1].paintedMask == preview);
    CHECK(maker.saveDraft(store, "Painted") == MakerSession::SaveDraftResult::Saved);
    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Painted"));
    CHECK(reopened.editor().groundSplats() == maker.editor().groundSplats());
    const auto play = reopened.buildPlaytestPuzzle();
    CHECK(play && play->groundSplats()[1].paintedMask == preview && play->groundPaint().size() == 4);
    CHECK(reopened.resizeDraft(11, 9));
    const auto resized = SplatCanvas::fromImage(reopened.editor().groundSplats()[1].paintedMask.image());
    CHECK(resized->width() == 11 * 32 && resized->height() == 9 * 32 && resized->weightAt(64, 16, 3) == 255);
    CHECK(reopened.undo() && reopened.editor().groundSplats()[1].paintedMask == preview);
    CHECK(reopened.removeGroundSplat(1) && reopened.editor().groundPaint().empty());
    CHECK(reopened.undo() && reopened.editor().groundSplats()[1].paintedMask == preview);
    reopened.selectGroundSplat(1);
    CHECK(reopened.resetGroundMask() && reopened.editor().groundSplats()[1].paintedMask == edited.paintedMask);
}

void testMakerFillsAndPicksGroundTextures()
{
    TEST("makerFillsAndPicksGroundTextures");
    using enum SplatBrush::Color;
    MakerSession maker;
    CHECK(maker.newDraft(9, 7));
    CHECK(maker.addGroundSplat());
    CHECK(!maker.lastGroundMaskPoint());
    CHECK(maker.groundMaskColorAt({ 2, 2 }, {}) == Layer0);
    CHECK(!maker.groundMaskColorAt({ 9.5f, 2 }, {}));
    CHECK(maker.beginGroundMaskStroke({ 2, 2 }, { .hardness = 1, .color = Layer2, .smoothing = 1.0f }, {}));
    CHECK(maker.continueGroundMaskStroke(Vec2 { 6, 2 }));
    CHECK(maker.endStroke());
    // Lifting the brush brings the smoothed paint to the pointer.
    CHECK(maker.groundMaskColorAt({ 6.5f, 2 }, {}) == Layer2);
    CHECK(maker.lastGroundMaskPoint() == Vec2(6.0f, 2.0f));
    const auto stroke = maker.editor().groundSplats().at(0).paintedMask;

    const SplatBrush fill { .color = Layer3, .tool = SplatBrush::Tool::Fill };
    CHECK(maker.beginGroundMaskStroke({ 3, 2 }, fill, {}));
    CHECK(!maker.continueGroundMaskStroke(Vec2 { 8, 6 }));
    CHECK(maker.endStroke());
    CHECK(maker.groundMaskColorAt({ 6, 2 }, {}) == Layer3);
    CHECK(maker.groundMaskColorAt({ 8, 6 }, {}) == Layer0);
    CHECK(maker.undo() && maker.editor().groundSplats().at(0).paintedMask == stroke);
    // A fill that finds its own texture is no edit.
    CHECK(maker.beginGroundMaskStroke({ 3, 2 }, { .color = Layer2, .tool = SplatBrush::Tool::Fill }, {}));
    CHECK(!maker.endStroke());
    CHECK(maker.canRedo());
    CHECK(!maker.beginGroundMaskStroke({ 3, 2 }, { .flow = 0.0f }, {}));
    // Where the last stroke ended moves with the ground, and goes with it.
    CHECK(maker.resizeDraft({ .origin = { -1, 0 }, .size = { 10, 7 } }, false, {}));
    CHECK(maker.lastGroundMaskPoint() == Vec2(7.0f, 2.0f));
    CHECK(maker.newDraft(9, 7) && !maker.lastGroundMaskPoint());
}

void testMakerOverworldBlendMaskSeam()
{
    TEST("makerOverworldBlendMaskSeam");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(3, 3));
    maker.selectTile(TileType::CliffWall);
    CHECK(maker.beginStroke({ 3, 1 }) && maker.endStroke());
    const auto east = maker.overworldLayout().screens.back().id;
    CHECK(maker.addGroundSplat());
    const auto blank = maker.editor().groundSplats().front().paintedMask;
    maker.setGroundAssignmentPainting(true);
    CHECK(!maker.beginStroke({ 3, 1, 1 }, MakerSession::StrokeMode::Brush));
    CHECK(maker.selectOverworldScreen(east));
    CHECK(maker.addGroundSplat());
    CHECK(maker.addGroundSplat());
    // Match the active map by its material palette/name when another map has the same materials.
    CHECK(maker.selectOverworldScreen(1));
    maker.toggleFullOverworld();
    CHECK(!maker.showFullOverworld());
    const auto brush = SplatCanvas::Brush { .radiusTiles = 0.75f, .hardness = 1,
        .color = SplatCanvas::BrushColor::Layer2 };
    CHECK(maker.beginGroundMaskStroke({2.95f, 1.5f}, brush, {}));
    CHECK(maker.groundMaskTargets().size() == 2);
    CHECK(maker.endStroke());
    const auto painted = maker.overworldDraft();
    const auto westMap = maker.overworldDefinition(1)->groundSplats.at(0).paintedMask;
    const auto eastMap = maker.overworldDefinition(east)->groundSplats.at(0).paintedMask;
    CHECK(SplatCanvas::fromImage(westMap.image())->weightAt(94, 48, 2) == 255);
    CHECK(SplatCanvas::fromImage(eastMap.image())->weightAt(1, 48, 2) == 255);
    CHECK(maker.overworldDefinition(east)->groundSplats.at(1).paintedMask == blank);
    CHECK(maker.undo() && maker.overworldDefinition(east)->groundSplats.at(0).paintedMask == blank);
    CHECK(maker.overworldDefinition(1)->groundSplats.at(0).paintedMask == blank);
    CHECK(maker.redo());
    CHECK(maker.saveDraft(store, "Seam") == MakerSession::SaveDraftResult::Saved);
    const auto saved = store.loadOverworld("Seam");
    CHECK(saved.definitions.size() == painted.definitions.size());
    for (const auto& component : saved.definitions)
        CHECK(component.definition == *maker.overworldDefinition(component.screen));
}

void testMakerClonesNamedMaskOnFirstStroke()
{
    TEST("makerClonesNamedMaskOnFirstStroke");
    MakerSession maker;
    CHECK(maker.newDraft(3, 2));
    CHECK(maker.addGroundSplat({ "Garden", "Grass", "Stone", "GardenMask" }));
    // A legacy grayscale file is interpreted as the green layer's weight.
    ImageData source = SplatCanvas::createForBoard(3, 2).toImage();
    std::ranges::fill(source.rgba, std::byte{128});
    source.sourceChannels = 1;
    unsigned loads = 0;
    const MakerSession::GroundMaskLoader load = [&](std::string_view name) {
        CHECK(name == "GardenMask");
        ++loads;
        return std::optional(source);
    };
    SplatCanvas::Brush brush { .radiusTiles = 0.25f, .hardness = 1,
        .color = SplatCanvas::BrushColor::Layer2 };
    CHECK(maker.beginGroundMaskStroke({0.5f, 0.5f}, brush, load));
    CHECK(maker.endStroke());
    const auto mask = maker.editor().groundSplats().at(0).paintedMask;
    const auto canvas = SplatCanvas::fromImage(mask.image());
    CHECK(canvas->weightAt(16, 16, 2) == 255 && canvas->weightAt(65, 40, 1) == 128);
    CHECK(maker.beginGroundMaskStroke({1.5f, 0.5f}, brush, load));
    CHECK(maker.endStroke());
    CHECK(loads == 1);
    CHECK(maker.undo() && maker.editor().groundSplats().at(0).paintedMask == mask);
    CHECK(maker.undo() && !maker.editor().groundSplats().at(0).paintedMask);
    CHECK(!maker.beginGroundMaskStroke({0.5f, 0.5f}, brush, {}));
    CHECK(!maker.strokeActive() && !maker.editor().groundSplats().at(0).paintedMask);
    CHECK(maker.canRedo());
}

void testMakerWorldSaveRefreshesEveryLinkedScreen()
{
    TEST("makerWorldSaveRefreshesEveryLinkedScreen");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MoodLibrary library(directory.root / "moods.json");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(9, 7));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 9, 3 }));
    CHECK(maker.endStroke());
    if (maker.overworldLayout().screens.size() != 2) {
        CHECK(false);
        return;
    }
    const auto neighbor = maker.overworldLayout().screens.back().id;
    const NamedLightingMood old { "Silver", { .sunIntensity = 0.6f } };
    const NamedLightingMood updated { "Silver", { .sunIntensity = 1.8f } };
    CHECK(maker.setLighting(BoardLighting { 11, 22, LightingMood::Daylight, old }));
    CHECK(maker.selectOverworldScreen(neighbor));
    CHECK(maker.setLighting(BoardLighting { 33, 44, LightingMood::Daylight, old }));
    CHECK(library.save(updated));
    CHECK(maker.saveDraft(store, "Linked", false, &library) == MakerSession::SaveDraftResult::Saved);
    const auto draft = store.loadOverworld("Linked");
    for (const auto& component : draft.definitions) {
        const auto expected = component.screen == neighbor
            ? BoardLighting { 33, 44, LightingMood::Daylight, updated }
            : BoardLighting { 11, 22, LightingMood::Daylight, updated };
        CHECK(component.definition.lighting == expected);
        CHECK(maker.overworldDefinition(component.screen)->lighting == expected);
    }
}

void testSaveCollisionPreservesDraftAndHistory()
{
    TEST("makerSaveCollisionPreservesDraftAndHistory");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.saveDraft(store, "First") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.saveDraft(store, "Second") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.beginStroke({ 1, 5 }));
    CHECK(maker.endStroke());
    CHECK(maker.saveDraft(store, "First") == MakerSession::SaveDraftResult::NameExists);
    CHECK(maker.draftName() == "Second");
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.editor().canUndo());

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "First"));
    CHECK(tileAt(reopened, { 1, 5, 1 }) == TileType::Air);
    CHECK(maker.saveDraft(store, "First", true) == MakerSession::SaveDraftResult::Saved);
    CHECK(reopened.loadDraft(store, "First"));
    CHECK(tileAt(reopened, { 1, 5, 1 }) == TileType::Wall);
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.editor().canUndo());
}

void testNewDraftStartsWithBlankBoardAndHistory()
{
    TEST("makerNewDraftStartsWithBlankBoardAndHistory");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.beginStroke({ 2, 4 }));
    CHECK(maker.endStroke());
    CHECK(maker.saveDraft(store, "Original") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.beginStroke({ 1, 4 }));
    CHECK(maker.endStroke());
    CHECK(maker.undo());
    CHECK(maker.editor().canUndo());
    CHECK(maker.editor().canRedo());
    maker.selectTile(TileType::ConveyorRight);
    maker.setTool(MakerSession::Tool::Erase);
    maker.stepLayer(-1);
    CHECK(maker.beginStroke({ 0, 0 }));
    CHECK(maker.hasUnsavedChanges());

    CHECK(maker.newDraft(7, 3));
    CHECK(maker.draftName().empty());
    CHECK(!maker.hasUnsavedChanges());
    CHECK(!maker.strokeActive());
    CHECK(!maker.editor().canUndo());
    CHECK(!maker.editor().canRedo());
    CHECK(maker.editor().activeLayer() == 1);
    CHECK(maker.editor().selectedTile() == TileType::ConveyorRight);
    CHECK(maker.tool() == MakerSession::Tool::Erase);
    const std::vector<std::vector<std::string>> expected {
        std::vector<std::string>(3, std::string(7, tileTypeToChar(TileType::Ground))),
        std::vector<std::string>(3, std::string(7, tileTypeToChar(TileType::Air))),
    };
    CHECK(maker.editor().documentLayers() == expected);
    CHECK(maker.saveDraft(store, "Blank") == MakerSession::SaveDraftResult::Saved);

    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Blank"));
    CHECK(reopened.editor().documentLayers() == expected);
    CHECK(reopened.loadDraft(store, "Original"));
    CHECK(tileAt(reopened, { 2, 4, 1 }) == TileType::Wall);
}

void testNewDraftValidatesDimensionsBeforeReplacingBoard()
{
    TEST("makerNewDraftValidatesDimensionsBeforeReplacingBoard");
    MakerSession maker;
    CHECK(maker.beginStroke({ 0, 0 }));
    CHECK(!maker.newDraft(0, 4));
    CHECK(!maker.status().empty());
    CHECK(!maker.newDraft(5, MakerSession::maxDraftDimension + 1));
    CHECK(maker.strokeActive());
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.endStroke());
    CHECK(maker.editor().canUndo());
    CHECK(tileAt(maker, { 0, 0, 1 }) == TileType::Wall);

    const auto smallest = MakerSession::minDraftDimension;
    CHECK(maker.newDraft(smallest, smallest));
    CHECK(maker.editor().documentWidth() == smallest);
    CHECK(maker.editor().documentHeight() == smallest);
    CHECK(maker.previewCell({ 0, 0 }) == GridPosition3({ 0, 0, 1 }));
    CHECK(!maker.previewCell({ 1, 0 }));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 0, 0 }));
    CHECK(maker.endStroke());
    CHECK(maker.hasUnsavedChanges());
    CHECK(maker.undo());
    CHECK(!maker.hasUnsavedChanges());

    const auto largest = MakerSession::maxDraftDimension;
    CHECK(maker.newDraft(largest, largest));
    CHECK(maker.editor().documentWidth() == largest);
    CHECK(maker.editor().documentHeight() == largest);
    CHECK(maker.editor().documentDepth() == 2);
}

void testResizeDraftPreservesTilesAndHistory()
{
    TEST("makerResizeDraftPreservesTilesAndHistory");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(3, 4));
    maker.selectTile(TileType::PressurePlate);
    CHECK(maker.beginStroke({ 2, 3 }));
    CHECK(maker.endStroke());
    maker.selectTile(TileType::Rock);
    CHECK(maker.beginStroke({ 2, 3 }));
    CHECK(maker.endStroke());
    maker.stepLayer(-1);
    CHECK(maker.saveDraft(store, "Board") == MakerSession::SaveDraftResult::Saved);
    const auto original = maker.editor().documentDefinition();
    const auto history = maker.editor().historyStats().undoRecords;

    constexpr auto maxSize = MakerSession::maxDraftDimension;
    CHECK(maker.resizeTileLossCount(maxSize, maxSize) == 0);
    CHECK(maker.resizeDraft(maxSize, maxSize));
    CHECK(maker.editor().documentWidth() == maxSize);
    CHECK(maker.editor().documentHeight() == maxSize);
    CHECK(maker.editor().activeLayer() == 0);
    CHECK(maker.editor().selectedTile() == TileType::Rock);
    CHECK(maker.draftName() == "Board");
    CHECK(maker.hasUnsavedChanges());
    CHECK(tileAt(maker, { 2, 3, 1 }) == TileType::Rock);
    CHECK(maker.editor().documentPlateAt({ 2, 3, 1 }) == TileType::PressurePlate);
    constexpr auto edge = static_cast<int>(maxSize - 1);
    CHECK(tileAt(maker, { edge, edge, 0 }) == TileType::Ground);
    CHECK(tileAt(maker, { edge, edge, 1 }) == TileType::Air);
    CHECK(maker.editor().historyStats().undoRecords == history + 1);
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == original);
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.resizeDraft(3, 4));
    CHECK(maker.editor().canRedo());
    CHECK(maker.redo());
    CHECK(maker.hasUnsavedChanges());
    CHECK(store.load("Board").layers == original.layers);
}

void testResizeDraftReportsAndRestoresCroppedTiles()
{
    TEST("makerResizeDraftReportsAndRestoresCroppedTiles");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    const GridPosition3 removedPlate { 3, 1, 1 };
    const GridPosition3 keptPlate { 0, 1, 1 };
    const GridPosition3 keptGate { 1, 0, 1 };
    Puzzle::Definition draft {
        .layers = {
            std::vector<std::string>(2, std::string(4, tileTypeToChar(TileType::Ground))),
            std::vector<std::string>(2, std::string(4, tileTypeToChar(TileType::Air))),
        },
        .gates = { { .cell = keptGate, .pressurePlates = { keptPlate, removedPlate } } },
        .plates = { { .cell = removedPlate, .tile = TileType::PressurePlate } },
    };
    draft.layers[1][0][1] = tileTypeToChar(TileType::Gate);
    draft.layers[1][1][0] = tileTypeToChar(TileType::PressurePlate);
    draft.layers[1][1][3] = tileTypeToChar(TileType::Rock);
    store.save("Linked", draft);
    MakerSession maker;
    CHECK(maker.loadDraft(store, "Linked"));
    const auto original = maker.editor().documentDefinition();

    // Two ground tiles, a rock, and the plate under the rock are cropped.
    CHECK(maker.resizeTileLossCount(3, 2) == 4);
    CHECK(maker.resizeTileLossCount(4, 1) == 7);
    CHECK(maker.resizeTileLossCount(3, 1) == 8);
    CHECK(maker.editor().documentDefinition() == original);
    CHECK(!maker.resizeDraft(3, 2));
    CHECK(!maker.status().empty());
    CHECK(!maker.resizeDraft(0, 2, true));
    CHECK(maker.editor().documentDefinition() == original);
    CHECK(!maker.editor().canUndo());
    CHECK(!maker.hasUnsavedChanges());

    CHECK(maker.resizeDraft(3, 2, true));
    CHECK(maker.editor().documentWidth() == 3);
    CHECK(maker.editor().documentHeight() == 2);
    CHECK(maker.editor().coveredPlates().empty());
    CHECK(maker.editor().documentPlateAt(keptPlate) == TileType::PressurePlate);
    const auto resized = maker.editor().documentDefinition();
    CHECK(resized.gates.size() == 1);
    CHECK(resized.gates.at(0).cell == keptGate);
    CHECK(resized.gates.at(0).pressurePlates == std::vector<GridPosition3> { keptPlate });
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == original);
    CHECK(maker.redo());
    CHECK(maker.editor().documentDefinition() == resized);
    CHECK(maker.saveDraft(store, "Cropped") == MakerSession::SaveDraftResult::Saved);
    CHECK(store.load("Cropped").gates.at(0).pressurePlates == std::vector<GridPosition3> { keptPlate });
}

void testResizeDraftFromEachSide()
{
    TEST("makerResizeDraftFromEachSide");
    MakerSession maker;
    CHECK(maker.newDraft(4, 3));
    maker.selectTile(TileType::Rock);
    CHECK((maker.beginStroke({ 0, 1 }) && maker.endStroke()));
    maker.selectTile(TileType::Wall);
    CHECK((maker.beginStroke({ 3, 2 }) && maker.endStroke()));
    const auto original = maker.editor().documentDefinition();
    const auto history = maker.editor().historyStats().undoRecords;

    // Only what the chosen side takes away counts as lost.
    CHECK((maker.resizeTileLossCount({ { 1, 0 }, { 3, 3 } }) == 4)); // Ground and the rock.
    CHECK((maker.resizeTileLossCount({ { 0, 1 }, { 4, 2 } }) == 4 + (tileAt(maker, { 0, 0, 1 }) != TileType::Air)));
    CHECK((maker.resizeTileLossCount({ {}, { 3, 3 } }) == 4)); // Ground and the wall.
    CHECK((maker.resizeTileLossCount({ { 1, 0 }, { 2, 3 } }) == 8));
    CHECK((maker.resizeTileLossCount({ { -1, -1 }, { 6, 5 } }) == 0));
    CHECK((!maker.resizeDraft({ { 1, 0 }, { 3, 3 } })));
    CHECK(maker.editor().documentDefinition() == original);
    // The same size elsewhere is still a change, and loses a column.
    CHECK((!maker.resizeDraft({ { 1, 0 }, { 4, 3 } })));

    // An inspected tile and a selected area stay on their cells.
    CHECK((maker.inspectTile({ 0, 1, 1 })));
    maker.setTool(MakerSession::Tool::SelectArea);
    CHECK((maker.selectArea({ 0, 1, 1 }, { 2, 2, 1 })));
    CHECK((maker.resizeDraft({ { -1, -2 }, { 6, 5 } })));
    CHECK(maker.editor().documentWidth() == 6 && maker.editor().documentHeight() == 5);
    CHECK((tileAt(maker, { 1, 3, 1 }) == TileType::Rock && tileAt(maker, { 4, 4, 1 }) == TileType::Wall));
    CHECK((tileAt(maker, { 0, 3, 1 }) == TileType::Air && tileAt(maker, { 0, 0, 0 }) == TileType::Ground));
    CHECK((maker.selection() && maker.selection()->min == GridPosition3 { 1, 3, 1 } &&
        maker.selection()->max == GridPosition3 { 3, 4, 1 }));
    CHECK(maker.editor().historyStats().undoRecords == history + 1);
    CHECK(maker.hasUnsavedChanges());

    // Cutting through the selected area drops it.
    CHECK((maker.resizeDraft({ { 2, 0 }, { 4, 5 } }, true)));
    CHECK(!maker.selection());
    CHECK(maker.undo());
    CHECK((maker.selectArea({ 0, 0, 1 }, { 1, 1, 1 })));
    CHECK((maker.inspectTile({ 1, 3, 1 })));
    // Going back renumbers the cells, so neither can be kept.
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == original);
    CHECK(!maker.selection() && !maker.tileProperties());
    CHECK((maker.redo() && tileAt(maker, { 1, 3, 1 }) == TileType::Rock));
    // An undo that keeps the size keeps the selection too.
    maker.setTool(MakerSession::Tool::Paint);
    CHECK((maker.beginStroke({ 5, 0 }) && maker.endStroke()));
    maker.setTool(MakerSession::Tool::SelectArea);
    CHECK((maker.selectArea({ 0, 0, 1 }, { 1, 1, 1 })));
    CHECK(maker.undo() && maker.selection());
}

void paintLinkTile(MakerSession& maker, GridPosition3 cell, TileType tile)
{
    maker.selectTile(tile);
    CHECK(maker.beginStroke({ cell.x, cell.y }));
    CHECK(maker.endStroke());
}

void testWiringProblemsFollowConnectionEdits()
{
    TEST("makerWiringProblemsFollowConnectionEdits");
    using Kind = MakerSession::ProblemKind;
    MakerSession maker;
    constexpr GridPosition3 gate { 0, 4, 1 }, plate { 0, 5, 1 };
    CHECK(maker.problems().empty());
    paintLinkTile(maker, gate, TileType::Gate);
    maker.selectTile(TileType::PressurePlate);
    CHECK(maker.beginStroke(plate, MakerSession::StrokeMode::Brush));
    const auto unwired = maker.problems();
    CHECK(maker.strokeActive() && unwired.size() == 2);
    const auto hasProblem = [&](Kind kind, GridPosition3 cell) {
        return std::ranges::any_of(unwired, [&](const auto& problem) {
            return problem.kind == kind && problem.cell == cell && !problem.screen;
        });
    };
    CHECK(hasProblem(Kind::UnwiredDevice, gate));
    CHECK(hasProblem(Kind::UnusedSignalSource, plate));
    CHECK(maker.endStroke());
    paintLinkTile(maker, plate, TileType::Rock);
    CHECK(maker.problems() == unwired);

    maker.setTool(MakerSession::Tool::Connect);
    CHECK(maker.connectCell(gate));
    CHECK(maker.problems() == unwired);
    CHECK(maker.connectCell(plate));
    CHECK(maker.problems().empty());
    CHECK(maker.undo());
    CHECK(maker.problems() == unwired);
    CHECK(maker.redo());
    CHECK(maker.problems().empty());

    maker.setTool(MakerSession::Tool::Paint);
    paintLinkTile(maker, { 1, 4, 1 }, TileType::EnemyGate);
    paintLinkTile(maker, { 2, 4, 1 }, TileType::MinecartGate);
    CHECK(maker.problems().empty());
}

void testNativeLayerEditingAndDeletion()
{
    TEST("makerNativeLayerEditingAndDeletion");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(4, 3));
    auto definition = maker.editor().documentDefinition();
    definition.layers[1][1][0] = tileTypeToChar(TileType::Wall);
    definition.decorations.push_back({ .model = "Stone", .position = { 0.5f, 1.5f, 1.25f } });
    definition.decorations.push_back({ .model = "Stone", .position = { 1.5f, 1.5f, 0.75f } });
    store.save("Layers", definition);
    CHECK(maker.loadDraft(store, "Layers"));
    if (maker.editor().activeLayer() != 1) CHECK(maker.selectLayer(1));
    CHECK(maker.canAddLayer());
    CHECK(maker.addLayer(true));
    CHECK(maker.editor().documentDepth() == 3);
    CHECK(maker.editor().activeLayer() == 2);
    CHECK(tileAt(maker, { 0, 1, 2 }) == TileType::Air);
    CHECK(maker.setWaterLayer(true));
    CHECK(maker.editor().waterLayer() == 2U);
    CHECK(maker.selectLayer(1));
    CHECK(maker.addLayer(false));
    CHECK(maker.editor().documentDepth() == 4);
    CHECK(maker.editor().activeLayer() == 1);
    CHECK(maker.editor().waterLayer() == 3U);
    CHECK(tileAt(maker, { 0, 1, 2 }) == TileType::Wall);
    CHECK(maker.editor().decorations().front().position.z == 2.25f);

    CHECK(maker.selectLayer(2));
    const auto before = maker.editor().documentDefinition();
    const auto loss = maker.layerLoss();
    CHECK(loss.tiles == 1 && loss.decorations == 1 && !loss.water);
    CHECK(!maker.deleteLayer());
    CHECK(maker.editor().documentDefinition() == before);
    CHECK(maker.deleteLayer(true));
    CHECK(maker.editor().documentDepth() == 3);
    CHECK(maker.editor().waterLayer() == 2U);
    CHECK(maker.editor().decorations().size() == 1);
    if (maker.editor().decorations().size() == 1) {
        CHECK(maker.editor().decorations().front().position.z == 0.75f);
    }
    CHECK(maker.undo());
    CHECK(maker.editor().documentDefinition() == before);
    CHECK(maker.redo());
    CHECK(maker.editor().documentDepth() == 3);
    CHECK(maker.setWaterLayer(false));
    CHECK(!maker.editor().waterLayer());
    CHECK(maker.undo());
    CHECK(maker.editor().waterLayer() == 2U);
}

void testNativeDeviceProperties()
{
    TEST("makerNativeDeviceProperties");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(7, 4));
    constexpr GridPosition3 gate { 0, 1, 1 }, plate { 1, 1, 1 }, cart { 3, 2, 1 }, elevator { 6, 1, 1 };
    paintLinkTile(maker, gate, TileType::Gate);
    paintLinkTile(maker, plate, TileType::LockPlate);
    paintLinkTile(maker, plate, TileType::Rock);
    for (int x = 2; x <= 4; ++x) paintLinkTile(maker, { x, 2, 1 }, TileType::RailStopEastWest);
    paintLinkTile(maker, cart, TileType::Minecart);

    CHECK(maker.inspectTile(gate));
    CHECK(maker.tileProperties().has_value());
    CHECK(maker.setInspectedGateStartOpen(true));
    CHECK(maker.editor().gates().front().startOpen);
    CHECK(!maker.setInspectedLockPlateStartEnabled(true));
    CHECK(maker.undo());
    CHECK(!maker.editor().gates().front().startOpen);
    CHECK(maker.redo());

    CHECK(maker.inspectTile(plate));
    CHECK(maker.setInspectedLockPlateStartEnabled(true));
    CHECK(maker.editor().lockPlates().front().startEnabled);
    CHECK(maker.inspectTile(cart));
    const auto startingDirection = maker.editor().minecarts().front().initialDirection;
    const auto before = maker.editor().documentDefinition();
    CHECK(!maker.setInspectedMinecartDirection(0));
    CHECK(maker.editor().documentDefinition() == before);
    const uint8_t newDirection = startingDirection == 1 ? 3 : 1;
    CHECK(maker.setInspectedMinecartDirection(newDirection));
    CHECK(maker.editor().minecarts().front().initialDirection == newDirection);
    CHECK(maker.undo());
    CHECK(maker.editor().minecarts().front().initialDirection == startingDirection);
    CHECK(maker.redo());
    paintLinkTile(maker, elevator, TileType::Elevator);
    CHECK(maker.inspectTile(elevator));
    CHECK(maker.tileProperties()->elevatorStops == (std::vector<int> { 1, 2 }));
    CHECK(maker.editor().elevators().front().levels == (std::vector<int> { 1, 2 }));
    CHECK(maker.saveDraft(store, "Devices") == MakerSession::SaveDraftResult::Saved);
    const auto saved = store.load("Devices");
    CHECK(saved.gates.front().startOpen);
    CHECK(saved.lockPlates.front().startEnabled);
    CHECK(saved.minecarts.front().initialDirection == newDirection);
    CHECK(saved.elevators.front().levels == (std::vector<int> { 1, 2 }));
}

void testInspectPlacedTileVariants()
{
    TEST("makerInspectPlacedTileVariants");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(7, 4));
    const GridPosition3 start { 0, 1, 1 }, second { 1, 1, 1 }, beam { 2, 1, 1 };
    const GridPosition3 book { 3, 1, 1 }, wall { 4, 1, 1 };
    paintLinkTile(maker, start, TileType::Knight);
    paintLinkTile(maker, second, TileType::Rogue);
    paintLinkTile(maker, beam, TileType::PortalEast);
    paintLinkTile(maker, beam, TileType::BeamEmitterGreenEast);
    paintLinkTile(maker, book, TileType::LecternSouth);
    CHECK(maker.editLectern(book, "The light turns west."));
    paintLinkTile(maker, wall, TileType::WallStone03);
    maker.selectTile(TileType::GroundRock02);
    maker.rotateTile();
    const auto brush = maker.editor().recentTiles();
    const auto revision = maker.editRevision();
    CHECK(!maker.inspectTile({ 6, 3, 1 }));
    CHECK(maker.inspectTile(beam));
    CHECK(maker.tileProperties()->stack == (std::vector<TileType> {
        TileType::BeamEmitterGreenEast, TileType::PortalEast }));
    CHECK(maker.tileProperties()->variants.size() == 30);
    CHECK(!maker.setInspectedTileVariant(TileType::Rock));
    CHECK(!maker.setInspectedTileVariant(TileType::BeamEmitterGreenEast));
    CHECK(!maker.setInspectedTileRotation(1));
    CHECK(!maker.setInspectionFocus(2));
    CHECK(maker.editRevision() == revision);
    const auto before = maker.editor().documentDefinition();
    CHECK(maker.setInspectedTileVariant(TileType::BeamEmitterPinkWest));
    CHECK(maker.setInspectionFocus(1));
    CHECK(maker.tileProperties()->tile == TileType::PortalEast);
    CHECK(maker.setInspectedTileVariant(TileType::PortalNorth));
    CHECK(maker.editor().documentPlateAt(beam) == TileType::PortalNorth);
    CHECK(maker.editor().documentDefinition().portals == before.portals);
    CHECK(tileAt(maker, beam) == TileType::BeamEmitterPinkWest);
    CHECK(maker.undo() && maker.tileProperties()->tile == TileType::PortalEast);
    CHECK(maker.undo() && maker.editor().documentDefinition() == before);
    CHECK(maker.redo() && maker.redo());

    CHECK(maker.inspectTile(start));
    CHECK(maker.tileProperties()->variants.size() == characterRoster.size() - 1);
    CHECK(!maker.setInspectedTileVariant(TileType::Player));
    CHECK(maker.setInspectedTileVariant(TileType::Ranger));
    CHECK(tileAt(maker, second) == TileType::Rogue);
    CHECK(maker.inspectTile(book) && maker.tileProperties()->lectern);
    CHECK(maker.setInspectedTileVariant(TileType::LecternNorth));
    CHECK(maker.lecternAt(book)->text == "The light turns west.");
    CHECK(maker.inspectTile(wall));
    CHECK(maker.tileProperties()->rotationQuarterTurns == 0U);
    CHECK(maker.setInspectedTileRotation(3));
    CHECK(maker.setInspectedTileVariant(TileType::WallStone08));
    CHECK(maker.tileProperties()->rotationQuarterTurns == 3U);
    CHECK(maker.editor().recentTiles() == brush && maker.editor().selectedTile() == TileType::GroundRock02);
    CHECK(maker.editor().selectedTileQuarterTurns() == 1);
    CHECK(maker.saveDraft(store, "Properties") == MakerSession::SaveDraftResult::Saved);
    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Properties"));
    CHECK(tileAt(reopened, start) == TileType::Ranger);
    CHECK(tileAt(reopened, beam) == TileType::BeamEmitterPinkWest);
    CHECK(reopened.editor().documentPlateAt(beam) == TileType::PortalNorth);
    CHECK(reopened.editor().tileRotationQuarterTurns(wall) == 3U);
    CHECK(reopened.lecternAt(book)->text == "The light turns west.");

    const GridPosition3 water { 6, 3, 1 };
    CHECK(maker.setWaterLayer(true));
    paintLinkTile(maker, water, TileType::FenceEast);
    CHECK(maker.inspectTile(water) && maker.setInspectionFocus(1));
    CHECK(maker.tileProperties()->tile == TileType::Water);
    CHECK(!maker.setInspectedTileRotation(2));
    CHECK(maker.setInspectedTileVariant(TileType::StreamLeft));
    CHECK(maker.setInspectedTileVariant(TileType::StreamDown));
    CHECK(maker.setInspectedTileVariant(TileType::Water));
    CHECK(tileAt(maker, water) == TileType::Water);
}

void testInspectFencesAndSelectors()
{
    TEST("makerInspectFencesAndSelectors");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(4, 3));
    constexpr GridPosition3 edge { 3, 1, 1 }, flag { 1, 1, 1 };
    paintLinkTile(maker, edge, TileType::FenceNorth);
    paintLinkTile(maker, edge, TileType::FenceSouth);
    paintLinkTile(maker, { 4, 1, 1 }, TileType::FenceWest);
    CHECK(maker.inspectTile(edge));
    CHECK(maker.tileProperties()->tile == TileType::FenceNorth);
    CHECK(maker.tileProperties()->variants == (std::vector<TileType> {
        TileType::FenceNorth, TileType::FenceWest }));
    CHECK(!maker.setInspectedTileVariant(TileType::FenceSouth));
    CHECK(!maker.setInspectedTileVariant(TileType::FenceEast));
    CHECK(maker.setInspectedTileVariant(TileType::FenceWest));
    CHECK(maker.tileProperties()->tile == TileType::FenceWest);
    CHECK(maker.undo() && maker.tileProperties()->tile == TileType::FenceNorth);
    CHECK(maker.redo() && maker.tileProperties()->tile == TileType::FenceWest);
    CHECK(maker.editor().fences().size() == 2);

    maker.selectPuzzleSelectorBrush();
    CHECK(maker.beginStroke({ flag.x, flag.y }) && maker.endStroke());
    CHECK(maker.inspectTile(flag) && maker.tileProperties()->selector);
    CHECK(maker.attachSelectorPuzzle(flag, std::string("Destination")));
    paintLinkTile(maker, flag, TileType::FenceNorth);
    CHECK(maker.inspectTile(flag) && maker.tileProperties()->selector);
    CHECK(!maker.setInspectedTileVariant(TileType::Ground));
    CHECK(maker.setInspectionFocus(1));
    CHECK(maker.setInspectedTileVariant(TileType::FenceEast));
    CHECK(maker.puzzleSelectorAt(flag)->draftName == "Destination");
    paintLinkTile(maker, { 0, 0, 1 }, TileType::Player);
    CHECK(maker.inspectTile({ 0, 0, 1 }));
    CHECK(maker.tileProperties()->variants.empty());
    CHECK(!maker.setInspectedTileVariant(TileType::Knight));
}

void testOverworldLayersKeepComponentsAndReferencesAligned()
{
    TEST("makerOverworldLayersKeepComponentsAndReferencesAligned");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(4, 3));
    paintLinkTile(maker, { 1, 1, 1 }, TileType::Player);
    CHECK(maker.selectLayer(0));
    paintLinkTile(maker, { 4, 1, 0 }, TileType::Ground);
    CHECK(maker.overworldLayout().screens.size() == 2);
    if (maker.overworldLayout().screens.size() != 2) return;
    const auto east = maker.overworldLayout().screens.back().id;
    CHECK(maker.selectLayer(1));
    CHECK(maker.addLayer(true));
    CHECK(maker.overworldDefinition(east)->layers.size() == 3);
    CHECK(maker.setWaterLayer(true));
    CHECK(maker.overworldDefinition(1)->waterLayer == 2U);
    CHECK(maker.overworldDefinition(east)->waterLayer == 2U);

    constexpr GridPosition3 prerequisite { 2, 1, 2 }, dependent { 4, 1, 1 };
    maker.selectPuzzleSelectorBrush();
    CHECK(maker.beginStroke(prerequisite, MakerSession::StrokeMode::Brush));
    CHECK(maker.endStroke());
    CHECK(maker.selectLayer(1));
    CHECK(maker.beginStroke(dependent, MakerSession::StrokeMode::Brush));
    CHECK(maker.endStroke());
    maker.setTool(MakerSession::Tool::ConnectSelectors);
    CHECK(maker.clickPuzzleSelectorConnection(prerequisite));
    CHECK(maker.clickPuzzleSelectorConnection(dependent));
    CHECK(maker.puzzleSelectorConnections().size() == 1);

    CHECK(maker.selectLayer(2));
    const auto loss = maker.layerLoss();
    CHECK(loss.selectors == 1 && loss.water);
    CHECK(!maker.deleteLayer());
    CHECK(maker.deleteLayer(true));
    CHECK(maker.overworldDefinition(east)->layers.size() == 2);
    CHECK(!maker.overworldDefinition(east)->waterLayer);
    CHECK(!maker.puzzleSelectorAt(prerequisite));
    CHECK(maker.puzzleSelectorAt(dependent));
    CHECK(maker.puzzleSelectorConnections().empty());
    CHECK(maker.buildOverworldPlaytestMap().has_value());
    CHECK(maker.undo());
    CHECK(maker.overworldDefinition(east)->layers.size() == 3);
    CHECK(maker.overworldDefinition(east)->waterLayer == 2U);
    CHECK(maker.puzzleSelectorConnections().size() == 1);
    CHECK(maker.selectLayer(0));
    CHECK(maker.addLayer(false));
    CHECK(maker.overworldDefinition(east)->layers.size() == 4);
    CHECK(maker.overworldDefinition(east)->waterLayer == 3U);
    const auto shifted = maker.puzzleSelectorConnections();
    CHECK(shifted.size() == 1);
    if (shifted.size() == 1) {
        CHECK(shifted.front().source == (GridPosition3 { prerequisite.x, prerequisite.y, 3 }));
        CHECK(shifted.front().destination == (GridPosition3 { dependent.x, dependent.y, 2 }));
    }
}

void testConnectDeviceAndPreserveExistingDrivers()
{
    TEST("makerConnectDeviceAndPreserveExistingDrivers");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Group = Puzzle::LinkGroupKind;
    MakerSession maker;
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    const GridPosition3 gate { 0, 4, 1 }, otherGate { 1, 4, 1 };
    const GridPosition3 source { 0, 5, 1 }, extraSource { 1, 5, 1 }, otherSource { 2, 5, 1 };
    paintLinkTile(maker, gate, TileType::Gate);
    paintLinkTile(maker, otherGate, TileType::Gate);
    paintLinkTile(maker, source, TileType::PressurePlate);
    paintLinkTile(maker, source, TileType::Rock);
    paintLinkTile(maker, extraSource, TileType::ButtonNorth);
    paintLinkTile(maker, otherSource, TileType::LeverNorth);
    const auto& editor = maker.editor();
    CHECK(editor.linkEndpointAt(source)->kind == Kind::Object);
    CHECK(editor.linkSourcesForDevice(gate).empty());
    CHECK(editor.linkSourcesForDevice(otherGate).empty());
    CHECK(!linkColors::same(*editor.linkEndpointColor({ gate, Kind::Device }),
        *editor.linkEndpointColor({ source, Kind::Source })));
    CHECK(maker.saveDraft(store, "Wiring") == MakerSession::SaveDraftResult::Saved);
    maker.setTool(MakerSession::Tool::Connect);
    CHECK(!maker.beginStroke({ gate.x, gate.y }));
    CHECK(maker.connectCell(gate));
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.connectCell(source));
    CHECK(editor.linkSourcesForDevice(gate) == std::vector<GridPosition3> { source });
    CHECK(maker.hasUnsavedChanges());
    const Vec3 group = *editor.linkEndpointColor({ gate, Kind::Device });
    CHECK(editor.linkGroupName(Group::Device, group) == "Device group 1");
    CHECK(maker.undo());
    CHECK(editor.linkSourcesForDevice(gate).empty());
    CHECK(editor.linkGroupName(Group::Device, group).empty());
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(editor.linkSourcesForDevice(gate) == std::vector<GridPosition3> { source });

    CHECK(maker.connectCell(extraSource));
    const std::vector<GridPosition3> twoSources { source, extraSource };
    CHECK(editor.linkSourcesForDevice(gate) == twoSources);
    maker.clearLinkSelection();
    CHECK(maker.connectCell(otherGate));
    CHECK(maker.connectCell(otherSource));
    maker.clearLinkSelection();
    CHECK(maker.connectCell(gate));
    CHECK(maker.connectCell(otherSource));
    const std::vector<GridPosition3> threeSources { source, extraSource, otherSource };
    CHECK(editor.linkSourcesForDevice(gate) == threeSources);
    CHECK(editor.linkSourcesForDevice(otherGate) == std::vector<GridPosition3> { otherSource });
    CHECK(linkColors::same(group, *editor.linkEndpointColor({ gate, Kind::Device })));
    CHECK(maker.renameLinkGroup(Group::Device, group, "North gate"));
    CHECK(!maker.createSelectedLinkGroup("north gate"));
    CHECK(!maker.createSelectedLinkGroup("bad\nname"));
    CHECK(maker.saveDraft(store, "Wiring", true) == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.loadDraft(store, "Wiring"));
    CHECK(loaded.editor().linkGroupName(Group::Device, group) == "North gate");
    CHECK(loaded.editor().linkSourcesForDevice(gate) == threeSources);
    CHECK(loaded.editor().linkSourcesForDevice(otherGate) == std::vector<GridPosition3> { otherSource });
    CHECK(loaded.buildPlaytestPuzzle()->gateAt(gate)->pressurePlates == threeSources);
    CHECK(maker.disconnectSelectedLink());
    CHECK(editor.linkSourcesForDevice(gate).empty());
    CHECK(editor.linkSourcesForDevice(otherGate) == std::vector<GridPosition3> { otherSource });
    CHECK(maker.assignSelectedLinkGroup(group));
    CHECK(editor.linkSourcesForDevice(gate) == twoSources);
}

void testButtonFansOutToPistonsAndDisconnectsTheSelectedEndpoint()
{
    TEST("makerButtonFansOutToPistonsAndDisconnectsTheSelectedEndpoint");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Endpoint = PuzzleEditor::LinkEndpoint;
    MakerSession maker;
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    constexpr GridPosition3 button { 0, 5, 1 };
    constexpr std::array pistons {
        GridPosition3 { 0, 4, 1 }, GridPosition3 { 2, 4, 1 },
        GridPosition3 { 4, 4, 1 }, GridPosition3 { 6, 4, 1 },
    };
    constexpr std::array tiles { TileType::PistonNorth, TileType::PistonEast,
        TileType::PistonSouth, TileType::PistonWest };
    paintLinkTile(maker, button, TileType::ButtonNorth);
    for (std::size_t i = 0; i < pistons.size(); ++i)
        paintLinkTile(maker, pistons[i], tiles[i]);
    maker.setTool(MakerSession::Tool::Connect);
    const auto& editor = maker.editor();
    CHECK(maker.connectCell(button));
    for (const auto piston : pistons) {
        CHECK(maker.connectCell(piston));
        CHECK((maker.selectedLinkEndpoint() == Endpoint { button, Kind::Source }));
        CHECK(editor.linkSourcesForDevice(piston) == std::vector<GridPosition3> { button });
    }
    const auto wired = editor.documentDefinition();
    CHECK(maker.saveDraft(store, "Piston button") == MakerSession::SaveDraftResult::Saved);
    const auto revision = maker.editRevision();

    // Existing wires select their other endpoint, without editing the draft.
    CHECK(maker.connectCell(pistons.front()));
    CHECK((maker.selectedLinkEndpoint() == Endpoint { pistons.front(), Kind::Device }));
    CHECK(maker.connectCell(button));
    CHECK((maker.selectedLinkEndpoint() == Endpoint { button, Kind::Source }));
    CHECK(maker.editRevision() == revision && !maker.hasUnsavedChanges());
    CHECK(editor.documentDefinition() == wired);

    CHECK(maker.connectCell(pistons.front()));
    CHECK(maker.disconnectSelectedLink());
    CHECK(editor.linkSourcesForDevice(pistons.front()).empty());
    for (std::size_t i = 1; i < pistons.size(); ++i)
        CHECK(editor.linkSourcesForDevice(pistons[i]) == std::vector<GridPosition3> { button });
    CHECK(maker.undo());
    CHECK(editor.documentDefinition() == wired && !maker.hasUnsavedChanges());

    CHECK(maker.connectCell(button));
    CHECK((maker.selectedLinkEndpoint() == Endpoint { button, Kind::Source }));
    CHECK(maker.disconnectSelectedLink());
    for (const auto piston : pistons)
        CHECK(editor.linkSourcesForDevice(piston).empty());
    CHECK(editor.devicesDrivenBy(button).empty());
    const auto disconnected = editor.documentDefinition();
    CHECK(maker.undo() && editor.documentDefinition() == wired);
    CHECK(maker.redo() && editor.documentDefinition() == disconnected);
    CHECK(maker.saveDraft(store, "Piston button", true) == MakerSession::SaveDraftResult::Saved);
    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Piston button"));
    for (const auto piston : pistons)
        CHECK(reopened.editor().linkSourcesForDevice(piston).empty());
}

void testConnectPortalsAndMovableObjects()
{
    TEST("makerConnectPortalsAndMovableObjects");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Group = Puzzle::LinkGroupKind;
    MakerSession maker;
    const GridPosition3 first { 0, 4, 1 }, second { 1, 4, 1 }, third { 2, 4, 1 };
    const GridPosition3 rock { 0, 5, 1 }, ice { 1, 5, 1 }, lastRock { 2, 5, 1 };
    paintLinkTile(maker, first, TileType::PortalNorth);
    paintLinkTile(maker, second, TileType::PortalSouth);
    paintLinkTile(maker, third, TileType::PortalWest);
    paintLinkTile(maker, rock, TileType::Rock);
    paintLinkTile(maker, ice, TileType::Ice);
    paintLinkTile(maker, lastRock, TileType::Rock);
    CHECK(!maker.buildPlaytestPuzzle()->portalExit(first));
    maker.setTool(MakerSession::Tool::Connect);
    CHECK(maker.connectCell(first));
    CHECK(maker.connectCell(second));
    CHECK(maker.buildPlaytestPuzzle()->portalExit(first) == second);
    const GridPosition3 movedPortal { 3, 4, 1 };
    CHECK(maker.moveCell(first));
    CHECK(maker.moveCell({ movedPortal.x, movedPortal.y, 0 }));
    CHECK(maker.buildPlaytestPuzzle()->portalExit(movedPortal) == second);
    CHECK(maker.undo());
    CHECK(maker.buildPlaytestPuzzle()->portalExit(first) == second);
    CHECK(maker.connectCell(third));
    CHECK(!maker.status().empty());
    CHECK(maker.buildPlaytestPuzzle()->portalExit(first) == second);
    CHECK(maker.disconnectSelectedLink());
    CHECK(!maker.buildPlaytestPuzzle()->portalExit(second));
    CHECK(maker.connectCell(third));
    CHECK(maker.buildPlaytestPuzzle()->portalExit(first) == third);
    CHECK(maker.undo());
    CHECK(!maker.buildPlaytestPuzzle()->portalExit(first));

    maker.clearLinkSelection();
    CHECK(maker.connectCell(rock));
    CHECK(maker.connectCell(ice));
    const auto& editor = maker.editor();
    CHECK(editor.objectLinks().size() == 2);
    const Vec3 group = *editor.linkEndpointColor({ rock, Kind::Object });
    CHECK(editor.linkGroupName(Group::Object, group) == "Sync group 1");
    CHECK(maker.selectLinkEndpoint({ lastRock, Kind::Object }));
    CHECK(maker.assignSelectedLinkGroup(group));
    CHECK(editor.objectLinks().size() == 3);
    CHECK(maker.createSelectedLinkGroup("Spare rocks"));
    const Vec3 spare = *editor.linkEndpointColor({ lastRock, Kind::Object });
    CHECK(!linkColors::same(group, spare));
    CHECK(maker.disconnectSelectedLink());
    CHECK(!editor.linkEndpointColor({ lastRock, Kind::Object }));
    CHECK(editor.linkGroupName(Group::Object, spare) == "Spare rocks");
    CHECK(maker.assignSelectedLinkGroup(spare));
    CHECK(editor.linkEndpointColor({ lastRock, Kind::Object }) == spare);
    const GridPosition3 movedRock { 3, 5, 1 };
    CHECK(maker.moveCell(rock));
    CHECK(maker.moveCell({ movedRock.x, movedRock.y, 0 }));
    CHECK(editor.linkEndpointColor({ movedRock, Kind::Object }) == group);
    CHECK(editor.linkEndpointColor({ ice, Kind::Object }) == group);
    CHECK(!editor.linkEndpointColor({ rock, Kind::Object }));
}

void testConnectKeepsLegacyExplicitEdges()
{
    TEST("makerConnectKeepsLegacyExplicitEdges");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Group = Puzzle::LinkGroupKind;
    MakerSession maker;
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    auto definition = maker.editor().documentDefinition();
    const GridPosition3 first { 0, 4, 1 }, second { 1, 4, 1 };
    const GridPosition3 shared { 0, 5, 1 }, a { 1, 5, 1 }, b { 2, 5, 1 };
    const Vec3 color { 0.3f, 0.2f, 0.9f };
    const auto setTile = [&](GridPosition3 cell, TileType tile) {
        definition.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)]
            [static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
    };
    for (const auto gate : { first, second }) setTile(gate, TileType::Gate);
    for (const auto source : { shared, a, b }) {
        setTile(source, TileType::PressurePlate);
    }
    const std::vector<GridPosition3> firstSources { shared, a };
    const std::vector<GridPosition3> secondSources { shared, b };
    definition.gates = { { .cell = first, .pressurePlates = firstSources, .color = color, .startOpen = true },
        { .cell = second, .pressurePlates = secondSources, .color = color } };
    store.save("Legacy", definition);
    CHECK(maker.loadDraft(store, "Legacy"));
    CHECK(maker.editor().linkSourcesForDevice(first) == firstSources);
    CHECK(maker.editor().linkSourcesForDevice(second) == secondSources);
    CHECK(maker.problems().empty());
    CHECK(maker.renameLinkGroup(Group::Device, color, "Legacy wiring"));
    CHECK(maker.saveDraft(store, "Legacy", true) == MakerSession::SaveDraftResult::Saved);
    CHECK(store.load("Legacy").gates.at(0).pressurePlates == firstSources);
    CHECK(store.load("Legacy").gates.at(1).pressurePlates == secondSources);
    CHECK(maker.selectLinkEndpoint({ shared, Kind::Source }));
    CHECK(maker.disconnectSelectedLink());
    CHECK(maker.editor().linkSourcesForDevice(first) == std::vector<GridPosition3> { a });
    CHECK(maker.editor().linkSourcesForDevice(second) == std::vector<GridPosition3> { b });
    const auto problems = maker.problems();
    CHECK(problems.size() == 1 && problems.front().kind == MakerSession::ProblemKind::UnusedSignalSource &&
        problems.front().cell == shared);
    CHECK(maker.undo());
    CHECK(maker.editor().linkSourcesForDevice(first) == firstSources);
    CHECK(maker.editor().linkSourcesForDevice(second) == secondSources);

    const GridPosition3 movedSource { 3, 5, 1 };
    const GridPosition3 movedGate { 3, 4, 1 };
    const std::vector<GridPosition3> movedFirstSources { shared, movedSource };
    CHECK(maker.moveCell(a));
    CHECK(maker.moveCell({ movedSource.x, movedSource.y, 0 }));
    CHECK(maker.editor().linkSourcesForDevice(first) == movedFirstSources);
    CHECK(maker.editor().linkSourcesForDevice(second) == secondSources);
    CHECK(maker.editor().linkEndpointColor({ movedSource, Kind::Source }) == color);
    CHECK(maker.moveCell(first));
    CHECK(maker.moveCell({ movedGate.x, movedGate.y, 0 }));
    CHECK(maker.editor().linkSourcesForDevice(movedGate) == movedFirstSources);
    CHECK(maker.buildPlaytestPuzzle()->gateAt(movedGate)->startOpen);
    CHECK(maker.undo());
    CHECK(maker.editor().linkSourcesForDevice(first) == movedFirstSources);
    CHECK(maker.undo());
    CHECK(maker.editor().linkSourcesForDevice(first) == firstSources);
    CHECK(maker.editor().linkSourcesForDevice(second) == secondSources);
}

void testRecolorLinkGroupsPreservesNamespacesAndExplicitWires()
{
    TEST("makerRecolorLinkGroupsPreservesNamespacesAndExplicitWires");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Group = Puzzle::LinkGroupKind;
    MakerSession maker;
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    auto definition = maker.editor().documentDefinition();
    constexpr Vec3 originalColor { 0.1f, 0.2f, 0.3f };
    constexpr Vec3 deviceColor { 0.3f, 0.4f, 0.5f };
    constexpr Vec3 otherColor { 0.5f, 0.6f, 0.7f };
    constexpr Vec3 reservedColor { 0.7f, 0.8f, 0.9f };
    const GridPosition3 firstGate { 0, 4, 1 }, secondGate { 1, 4, 1 }, enemyGate { 2, 4, 1 };
    const GridPosition3 shared { 0, 5, 1 }, firstPlate { 1, 5, 1 }, secondPlate { 2, 5, 1 };
    const GridPosition3 rock = shared;
    const GridPosition3 ice { 1, 6, 1 }, otherRock { 2, 6, 1 };
    const GridPosition3 firstPortal { 0, 7, 1 }, secondPortal { 1, 7, 1 }, otherPortal { 2, 7, 1 };
    const auto setTile = [&](GridPosition3 cell, TileType tile) {
        definition.layers[static_cast<std::size_t>(cell.z)][static_cast<std::size_t>(cell.y)]
            [static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
    };
    for (const auto cell : { firstGate, secondGate }) setTile(cell, TileType::Gate);
    setTile(enemyGate, TileType::EnemyGate);
    for (const auto cell : { firstPlate, secondPlate }) setTile(cell, TileType::PressurePlate);
    setTile(rock, TileType::Rock);
    setTile(ice, TileType::Ice);
    setTile(otherRock, TileType::Rock);
    for (const auto cell : { firstPortal, secondPortal, otherPortal }) setTile(cell, TileType::PortalNorth);

    const std::vector<GridPosition3> firstSources { shared, firstPlate };
    const std::vector<GridPosition3> secondSources { shared, secondPlate };
    definition.gates = {
        { .cell = firstGate, .pressurePlates = firstSources, .color = originalColor },
        { .cell = secondGate, .pressurePlates = secondSources, .color = originalColor },
        { .cell = enemyGate, .color = originalColor, .enemyGate = true },
    };
    definition.plates = { { .cell = shared, .tile = TileType::PressurePlate } };
    definition.linkColors = {
        { .cell = shared, .color = originalColor },
        { .cell = firstPlate, .color = originalColor },
        { .cell = secondPlate, .color = otherColor },
    };
    definition.objectLinks = {
        { .cell = rock, .color = originalColor },
        { .cell = ice, .color = originalColor },
        { .cell = otherRock, .color = deviceColor },
    };
    definition.portals = {
        { .cell = firstPortal, .color = originalColor },
        { .cell = secondPortal, .color = originalColor },
        { .cell = otherPortal, .color = deviceColor },
    };
    definition.linkGroupNames = {
        { .kind = Group::Device, .color = originalColor, .name = "Shared gates" },
        { .kind = Group::Device, .color = otherColor, .name = "Other signal" },
        { .kind = Group::Object, .color = originalColor, .name = "Moving together" },
        { .kind = Group::Object, .color = reservedColor, .name = "Empty sync group" },
    };
    store.save("Group colors", definition);
    CHECK(maker.loadDraft(store, "Group colors"));
    const auto& editor = maker.editor();
    const auto before = editor.documentDefinition();
    CHECK(maker.selectLinkEndpoint({ shared, Kind::Source }));
    CHECK(!maker.recolorSelectedLinkGroup(otherColor));
    CHECK(maker.status().find("already used") != std::string_view::npos);
    CHECK(!maker.recolorSelectedLinkGroup({ -1.0f, 0.0f, 0.0f }));
    CHECK(!maker.recolorSelectedLinkGroup({ 0.101f, 0.2f, 0.3f }));
    CHECK(!maker.hasUnsavedChanges());
    CHECK(!editor.canUndo());
    CHECK(editor.documentDefinition() == before);

    CHECK(maker.recolorSelectedLinkGroup(deviceColor));
    CHECK(maker.hasUnsavedChanges());
    CHECK(editor.linkEndpointColor({ firstGate, Kind::Device }) == deviceColor);
    CHECK(editor.linkEndpointColor({ secondGate, Kind::Device }) == deviceColor);
    CHECK(editor.linkEndpointColor({ shared, Kind::Source }) == deviceColor);
    CHECK(editor.linkEndpointColor({ firstPlate, Kind::Source }) == deviceColor);
    CHECK(editor.linkEndpointColor({ secondPlate, Kind::Source }) == otherColor);
    CHECK(editor.linkSourcesForDevice(firstGate) == firstSources);
    CHECK(editor.linkSourcesForDevice(secondGate) == secondSources);
    CHECK(editor.gates().at(2) == before.gates.at(2));
    CHECK(editor.linkGroupName(Group::Device, deviceColor) == "Shared gates");
    CHECK(editor.linkGroupName(Group::Device, originalColor).empty());
    CHECK(editor.linkGroupName(Group::Object, originalColor) == "Moving together");
    const auto afterDevice = editor.documentDefinition();
    CHECK(afterDevice.objectLinks == before.objectLinks);
    CHECK(afterDevice.portals == before.portals);
    CHECK(maker.undo());
    CHECK(editor.documentDefinition() == before);
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.redo());
    CHECK(editor.documentDefinition() == afterDevice);

    CHECK(maker.selectLinkEndpoint({ rock, Kind::Object }));
    CHECK(!maker.recolorSelectedLinkGroup(deviceColor));
    CHECK(!maker.recolorSelectedLinkGroup(reservedColor));
    CHECK(editor.documentDefinition() == afterDevice);
    CHECK(maker.recolorSelectedLinkGroup(otherColor));
    CHECK(editor.linkEndpointColor({ rock, Kind::Object }) == otherColor);
    CHECK(editor.linkEndpointColor({ ice, Kind::Object }) == otherColor);
    CHECK(editor.linkEndpointColor({ otherRock, Kind::Object }) == deviceColor);
    CHECK(editor.linkGroupName(Group::Object, otherColor) == "Moving together");
    CHECK(editor.linkGroupName(Group::Device, otherColor) == "Other signal");

    CHECK(maker.selectLinkEndpoint({ firstPortal, Kind::Portal }));
    const auto beforePortals = editor.documentDefinition();
    CHECK(!maker.recolorSelectedLinkGroup(deviceColor));
    CHECK(editor.documentDefinition() == beforePortals);
    CHECK(maker.recolorSelectedLinkGroup(otherColor));
    CHECK(editor.linkEndpointColor({ firstPortal, Kind::Portal }) == otherColor);
    CHECK(editor.linkEndpointColor({ secondPortal, Kind::Portal }) == otherColor);
    CHECK(editor.linkEndpointColor({ otherPortal, Kind::Portal }) == deviceColor);
    CHECK(maker.undo());
    CHECK(editor.documentDefinition() == beforePortals);
    CHECK(maker.redo());

    CHECK(maker.saveDraft(store, "Group colors", true) == MakerSession::SaveDraftResult::Saved);
    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Group colors"));
    CHECK(reopened.editor().linkGroupName(Group::Device, deviceColor) == "Shared gates");
    CHECK(reopened.editor().linkGroupName(Group::Object, otherColor) == "Moving together");
    CHECK(reopened.editor().linkSourcesForDevice(firstGate) == firstSources);
    CHECK(reopened.editor().linkSourcesForDevice(secondGate) == secondSources);
    const auto puzzleBoard = reopened.buildPlaytestPuzzle();
    CHECK(puzzleBoard && puzzleBoard->portalExit(firstPortal) == secondPortal);
    CHECK(puzzleBoard && !puzzleBoard->portalExit(otherPortal));
}

template <auto FindDevice>
const std::vector<GridPosition3>* compiledLinkSources(const Puzzle& puzzleBoard, GridPosition3 cell)
{
    const auto* device = (puzzleBoard.*FindDevice)(cell);
    return device ? &device->pressurePlates : nullptr;
}

void testEverySignalSourceConnectsToEveryDeviceInEitherOrder()
{
    TEST("makerEverySignalSourceConnectsToEveryDeviceInEitherOrder");
    constexpr std::array sources {
        TileType::PressurePlate,
        TileType::ButtonNorth, TileType::ButtonEast, TileType::ButtonSouth, TileType::ButtonWest,
        TileType::LeverNorth, TileType::LeverEast, TileType::LeverSouth, TileType::LeverWest,
    };
    struct DeviceCase {
        TileType tile;
        const std::vector<GridPosition3>* (*compiledSources)(const Puzzle&, GridPosition3);
    };
    constexpr std::array devices {
        DeviceCase { TileType::Gate, compiledLinkSources<&Puzzle::gateAt> },
        DeviceCase { TileType::RotatorClockwise, compiledLinkSources<&Puzzle::rotatorAt> },
        DeviceCase { TileType::RotatorCounterClockwise, compiledLinkSources<&Puzzle::rotatorAt> },
        DeviceCase { TileType::LockPlate, compiledLinkSources<&Puzzle::lockPlateAt> },
        DeviceCase { TileType::Minecart, compiledLinkSources<&Puzzle::minecartAt> },
    };
    constexpr GridPosition3 sourceCell { 1, 5, 1 };
    constexpr GridPosition3 deviceCell { 4, 5, 1 };
    const std::vector<GridPosition3> expectedSources { sourceCell };
    const std::vector<GridPosition3> expectedDevices { deviceCell };

    for (const auto source : sources) {
        for (const auto& device : devices) {
            for (bool sourceFirst : { true, false }) {
                const auto context = std::string(tileTypeName(source)) + " / " +
                    std::string(tileTypeName(device.tile)) +
                    (sourceFirst ? " (source first)" : " (device first)");
                MakerSession maker;
                paintLinkTile(maker, sourceCell, source);
                if (device.tile == TileType::Minecart) {
                    paintLinkTile(maker, deviceCell, TileType::RailStopEastWest);
                    paintLinkTile(maker, { deviceCell.x + 1, deviceCell.y, deviceCell.z },
                        TileType::RailStopEastWest);
                }
                paintLinkTile(maker, deviceCell, device.tile);
                const auto& editor = maker.editor();
                CHECK_MESSAGE(editor.linkSourcesForDevice(deviceCell).empty(), context.c_str());
                maker.setTool(MakerSession::Tool::Connect);
                CHECK_MESSAGE(maker.connectCell(sourceFirst ? sourceCell : deviceCell), context.c_str());
                CHECK_MESSAGE(editor.linkSourcesForDevice(deviceCell).empty(), context.c_str());
                CHECK_MESSAGE(maker.connectCell(sourceFirst ? deviceCell : sourceCell), context.c_str());
                CHECK_MESSAGE(editor.linkSourcesForDevice(deviceCell) == expectedSources, context.c_str());
                CHECK_MESSAGE(editor.devicesDrivenBy(sourceCell) == expectedDevices, context.c_str());

                const auto puzzleBoard = maker.buildPlaytestPuzzle();
                CHECK_MESSAGE(puzzleBoard.has_value(), context.c_str());
                if (puzzleBoard) {
                    const auto* compiled = device.compiledSources(*puzzleBoard, deviceCell);
                    CHECK_MESSAGE(compiled && *compiled == expectedSources, context.c_str());
                    CHECK_MESSAGE(puzzleBoard->plateAt(sourceCell) == source, context.c_str());
                    if (device.tile == TileType::Minecart) {
                        CHECK_MESSAGE(puzzleBoard->minecartRoutes().front().stops.size() == 2, context.c_str());
                    }
                }
            }
        }
    }
}

void testCoveredConnectionUsesTheRequestedEndpoint()
{
    TEST("makerCoveredConnectionUsesTheRequestedEndpoint");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Endpoint = PuzzleEditor::LinkEndpoint;
    constexpr GridPosition3 sourceCell { 1, 5, 1 };
    constexpr GridPosition3 deviceCell { 4, 5, 1 };
    constexpr Endpoint source { sourceCell, Kind::Source };
    constexpr Endpoint device { deviceCell, Kind::Device };
    constexpr Endpoint sourceRock { sourceCell, Kind::Object };
    const std::vector<GridPosition3> expectedSources { sourceCell };

    for (const auto sourceTile : { TileType::PressurePlate, TileType::ButtonEast, TileType::LeverWest }) {
        for (const auto deviceTile : { TileType::RotatorClockwise, TileType::LockPlate }) {
            for (bool sourceFirst : { true, false }) {
                MakerSession maker;
                paintLinkTile(maker, sourceCell, sourceTile);
                paintLinkTile(maker, sourceCell, TileType::RoundRock);
                paintLinkTile(maker, deviceCell, deviceTile);
                paintLinkTile(maker, deviceCell, TileType::Rock);
                maker.setTool(MakerSession::Tool::Connect);
                const auto& editor = maker.editor();

                CHECK(maker.connectCell(sourceCell));
                CHECK(maker.selectedLinkEndpoint() == sourceRock);
                CHECK(maker.connectCell(deviceCell));
                CHECK(editor.objectLinks().size() == 2);
                CHECK(editor.linkSourcesForDevice(deviceCell).empty());
                const auto objectsBefore = editor.objectLinks();
                maker.clearLinkSelection();

                CHECK(maker.selectLinkEndpoint(sourceFirst ? source : device));
                CHECK(maker.linkTargetAt(sourceFirst ? deviceCell : sourceCell) ==
                    (sourceFirst ? device : source));
                CHECK(maker.connectCell(sourceFirst ? deviceCell : sourceCell));
                CHECK(editor.linkSourcesForDevice(deviceCell) == expectedSources);
                CHECK(maker.selectedLinkEndpoint() == (sourceFirst ? source : device));
                CHECK(editor.objectLinks() == objectsBefore);
                const auto puzzleBoard = maker.buildPlaytestPuzzle();
                CHECK(puzzleBoard.has_value());
                if (puzzleBoard) {
                    CHECK(puzzleBoard->plateAt(sourceCell) == sourceTile);
                    CHECK(puzzleBoard->plateAt(deviceCell) == deviceTile);
                    const auto* compiled = deviceTile == TileType::LockPlate
                        ? compiledLinkSources<&Puzzle::lockPlateAt>(*puzzleBoard, deviceCell)
                        : compiledLinkSources<&Puzzle::rotatorAt>(*puzzleBoard, deviceCell);
                    CHECK(compiled && *compiled == expectedSources);
                }
            }
        }
    }

    for (const auto deviceTile : { TileType::RotatorCounterClockwise, TileType::LockPlate }) {
        for (const auto occupant : { TileType::Knight, TileType::Enemy }) {
            MakerSession maker;
            paintLinkTile(maker, sourceCell, TileType::PressurePlate);
            paintLinkTile(maker, deviceCell, deviceTile);
            paintLinkTile(maker, deviceCell, occupant);
            maker.setTool(MakerSession::Tool::Connect);
            CHECK(maker.connectCell(deviceCell));
            CHECK(maker.selectedLinkEndpoint() == device);
            CHECK(maker.connectCell(sourceCell));
            CHECK(maker.editor().linkSourcesForDevice(deviceCell) == expectedSources);
        }
    }
}

void testConnectedStoneCombinationsMoveInPlaytest()
{
    TEST("makerConnectedStoneCombinationsMoveInPlaytest");
    using Kind = PuzzleEditor::LinkEndpointKind;
    using Endpoint = PuzzleEditor::LinkEndpoint;
    constexpr std::array stones {
        TileType::Rock, TileType::RoundRock, TileType::Crystal, TileType::SkippingCrystal,
        TileType::Ice,
    };
    constexpr GridPosition3 hero { 1, 0, 1 };
    constexpr GridPosition3 leader { 2, 0, 1 };
    constexpr GridPosition3 follower { 2, 1, 1 };
    constexpr GridPosition3 unrelated { 2, 2, 1 };

    for (const auto pushedTile : stones) {
        for (const auto followingTile : stones) {
            for (bool leaderFirst : { true, false }) {
                const auto context = std::string(tileTypeName(pushedTile)) + " / " +
                    std::string(tileTypeName(followingTile)) +
                    (leaderFirst ? " (leader first)" : " (follower first)");
                MakerSession maker;
                CHECK(maker.newDraft(8, 3));
                paintLinkTile(maker, hero, TileType::Rogue);
                paintLinkTile(maker, leader, pushedTile);
                paintLinkTile(maker, follower, followingTile);
                paintLinkTile(maker, unrelated, TileType::Rock);
                maker.setTool(MakerSession::Tool::Connect);
                const auto first = leaderFirst ? leader : follower;
                const auto second = leaderFirst ? follower : leader;
                CHECK_MESSAGE(maker.connectCell(first), context.c_str());
                CHECK_MESSAGE((maker.selectedLinkEndpoint() == Endpoint { first, Kind::Object }), context.c_str());
                CHECK_MESSAGE(maker.editor().objectLinks().empty(), context.c_str());
                CHECK_MESSAGE(maker.connectCell(second), context.c_str());

                const auto puzzleBoard = maker.buildPlaytestPuzzle();
                CHECK_MESSAGE(puzzleBoard.has_value(), context.c_str());
                if (!puzzleBoard) continue;
                CHECK_MESSAGE(puzzleBoard->movablesAreLinked(0, 1), context.c_str());
                CHECK_MESSAGE(!puzzleBoard->movablesAreLinked(0, 2), context.c_str());
                const auto initial = rules::initialState(*puzzleBoard);
                const auto after = rules::step(*puzzleBoard, initial, MoveDirection::Right);
                CHECK_MESSAGE(after.players.at(0).cell == leader, context.c_str());
                CHECK_MESSAGE(after.movables.at(0).cell.x > leader.x, context.c_str());
                CHECK_MESSAGE(after.movables.at(1).cell.x > follower.x, context.c_str());
                CHECK_MESSAGE(after.movables.at(2).cell == unrelated, context.c_str());
            }
        }
    }
}

void testMakerAutomaticElevator()
{
    TEST("makerAutomaticElevator");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(6, 4));
    constexpr GridPosition3 hero { 1, 1, 1 }, lift { 2, 1, 1 };
    paintLinkTile(maker, hero, TileType::Rogue);
    paintLinkTile(maker, lift, TileType::Elevator);
    CHECK(maker.editor().documentDepth() == 3);
    CHECK(maker.editor().elevators().front().levels == (std::vector<int> { 1, 2 }));
    CHECK(maker.problems().empty());
    maker.setTool(MakerSession::Tool::Connect);
    CHECK(!maker.connectCell(lift));
    CHECK(maker.undo());
    CHECK(maker.editor().documentDepth() == 2);
    CHECK(maker.editor().elevators().empty());
    CHECK(maker.redo());
    CHECK(maker.addLayer(true));
    // Inserting layer 2 between the two stops pushes the old upper stop up.
    const auto before = maker.editor().documentDefinition();
    CHECK(before.elevators.front().levels == (std::vector<int> { 1, 3 }));
    const auto revision = maker.editRevision();
    for (const auto& invalid : std::vector<std::vector<int>>{
             {}, {1}, {1, 4}, {-1, 1}, {1, 1}, {1, 2, 3}, {2, 3}}) {
        CHECK(!maker.setElevatorRoute(lift, invalid));
        CHECK(!maker.status().empty() && maker.editRevision() == revision);
    }
    CHECK(!maker.setElevatorRoute(hero, {1, 2}));
    CHECK(maker.editor().documentDefinition() == before);
    CHECK(maker.setElevatorRoute(lift, { 1, 2 }));
    CHECK(maker.undo() && maker.editor().documentDefinition() == before);
    CHECK(maker.redo());
    CHECK(maker.layerLoss().elevatorStops == 1);
    CHECK(!maker.deleteLayer(false));
    CHECK(maker.saveDraft(store, "Freight") == MakerSession::SaveDraftResult::Saved);
    MakerSession reopened;
    CHECK(reopened.loadDraft(store, "Freight"));
    const auto playable = reopened.buildPlaytestPuzzle();
    CHECK(playable.has_value());
    if (!playable) return;
    const auto boarded = rules::step(*playable, rules::initialState(*playable), MoveDirection::Right);
    const auto moved = rules::activate(*playable, boarded);
    CHECK(moved && moved->elevators.front().cell == (GridPosition3 { 2, 1, 2 }));
    CHECK(moved && moved->players.front().cell == moved->elevators.front().cell);

    // Properties still edit the lift when a unit covers it.
    paintLinkTile(reopened, lift, TileType::Rock);
    CHECK(reopened.inspectTile(lift));
    CHECK(reopened.tileProperties()->tile == TileType::Elevator);
    CHECK(reopened.tileProperties()->elevatorStops == (std::vector<int> { 1, 2 }));
    CHECK(reopened.setElevatorRoute(lift, { 1, 3 }));
    CHECK(reopened.editor().documentPlateAt(lift) == TileType::Elevator);
    CHECK(reopened.buildPlaytestPuzzle().has_value());
}

void testMakerOverworldElevatorRoute()
{
    TEST("makerOverworldElevatorRoute");
    TemporaryDraftDirectory directory;
    const MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(3, 3));
    constexpr GridPosition3 elevator { 1, 1, 1 };
    paintLinkTile(maker, elevator, TileType::Elevator);
    CHECK(maker.editor().elevators().front().levels == (std::vector<int> { 1, 2 }));
    CHECK(maker.addLayer(true));
    CHECK(maker.setElevatorRoute(elevator, { 1, 2 }));
    CHECK(maker.undo());
    CHECK(maker.overworldDefinition(maker.currentScreenId())->elevators.front().levels ==
        (std::vector<int> { 1, 3 }));
    CHECK(maker.redo());
    CHECK(maker.saveDraft(store, "Freight yard") == MakerSession::SaveDraftResult::Saved);
    const auto saved = store.loadOverworld("Freight yard");
    CHECK(saved.definitions.front().definition.elevators.front().levels == (std::vector<int> { 1, 2 }));

    // A sparse 38 by 38 layout fits two layers but not a third. Automatic
    // headroom must obey the same limit as the Add Layer command.
    CHECK(maker.newOverworldDraft(64, 64));
    for (int i = 1; i < 38; ++i)
        paintLinkTile(maker, { i * 64, i * 64, 1 }, TileType::Wall);
    CHECK(!maker.canAddLayer());
    const auto revision = maker.editRevision();
    maker.selectTile(TileType::Elevator);
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(!maker.endStroke());
    CHECK(maker.selectArea(elevator, { 2, 2, 1 }));
    CHECK(!maker.fillSelection());
    CHECK(maker.editRevision() == revision);
    CHECK(maker.editor().elevators().empty() && maker.editor().documentDepth() == 2);
}

void testRemainingMovablesFollowConnectedRock()
{
    TEST("makerRemainingMovablesFollowConnectedRock");
    using Endpoint = PuzzleEditor::LinkEndpoint;
    using Kind = PuzzleEditor::LinkEndpointKind;
    constexpr GridPosition3 hero { 0, 0, 1 };
    constexpr GridPosition3 rock { 1, 0, 1 };
    constexpr GridPosition3 follower { 3, 2, 1 };
    constexpr GridPosition3 rockDestination { 2, 0, 1 };
    constexpr GridPosition3 followerDestination { 4, 2, 1 };
    constexpr std::array followers {
        TileType::RobotNorth, TileType::RobotEast, TileType::RobotSouth, TileType::RobotWest,
        TileType::TurretNorth, TileType::TurretEast, TileType::TurretSouth, TileType::TurretWest,
        TileType::MagicMirrorNorthWest, TileType::MagicMirrorNorthEast,
        TileType::MagicMirrorSouthEast, TileType::MagicMirrorSouthWest, TileType::LilyPad,
    };
    for (const auto tile : followers) {
        const std::string context(tileTypeName(tile));
        MakerSession maker;
        CHECK(maker.newDraft(6, 3));
        if (tile == TileType::LilyPad) {
            maker.stepLayer(-1);
            paintLinkTile(maker, { 3, 2, 0 }, TileType::Water);
            paintLinkTile(maker, { 4, 2, 0 }, TileType::Water);
            maker.stepLayer(1);
        }
        paintLinkTile(maker, hero, TileType::Rogue);
        paintLinkTile(maker, rock, TileType::Rock);
        paintLinkTile(maker, follower, tile);
        maker.setTool(MakerSession::Tool::Connect);
        CHECK(maker.connectCell(follower));
        CHECK((maker.selectedLinkEndpoint() == Endpoint { follower, Kind::Object }));
        CHECK(maker.connectCell(rock));
        const auto puzzleBoard = maker.buildPlaytestPuzzle();
        CHECK_MESSAGE(puzzleBoard.has_value(), context.c_str());
        if (!puzzleBoard) continue;
        CHECK_MESSAGE(puzzleBoard->movablesAreLinked(0, 1), context.c_str());
        const auto moved = rules::step(*puzzleBoard, rules::initialState(*puzzleBoard), MoveDirection::Right, { .robot = 0 });
        CHECK_MESSAGE(moved.movables.at(0).cell == rockDestination, context.c_str());
        CHECK_MESSAGE(moved.movables.at(1).cell == followerDestination, context.c_str());
    }
}

void testPortalFacingsPairAndCrossInEitherOrder()
{
    TEST("makerPortalFacingsPairAndCrossInEitherOrder");
    constexpr std::array facings {
        TileType::PortalNorth, TileType::PortalEast, TileType::PortalSouth, TileType::PortalWest,
    };
    constexpr GridPosition3 entrance { 1, 1, 1 };
    constexpr GridPosition3 exit { 4, 2, 1 };
    for (const auto entranceTile : facings) {
        for (const auto exitTile : facings) {
            for (const bool entranceFirst : { true, false }) {
                MakerSession maker;
                CHECK(maker.newDraft(6, 4));
                paintLinkTile(maker, { 0, 0, 1 }, TileType::Rogue);
                paintLinkTile(maker, entrance, entranceTile);
                paintLinkTile(maker, exit, exitTile);
                maker.setTool(MakerSession::Tool::Connect);
                CHECK(maker.connectCell(entranceFirst ? entrance : exit));
                CHECK(maker.connectCell(entranceFirst ? exit : entrance));
                const auto puzzleBoard = maker.buildPlaytestPuzzle();
                CHECK(puzzleBoard.has_value());
                if (!puzzleBoard) continue;
                const auto entranceEdge = portalEdgeOffset(entranceTile);
                const auto exitEdge = portalEdgeOffset(exitTile);
                const auto forward = puzzleBoard->portalCrossing(entrance, entranceEdge);
                const auto reverse = puzzleBoard->portalCrossing(exit, exitEdge);
                const GridPosition forwardDirection { -exitEdge.x, -exitEdge.y };
                const GridPosition reverseDirection { -entranceEdge.x, -entranceEdge.y };
                CHECK(forward && forward->exit == exit && forward->direction == forwardDirection);
                CHECK(reverse && reverse->exit == entrance && reverse->direction == reverseDirection);
            }
        }
    }
}

void testMeshDecorationsAndLights()
{
    TEST("makerMeshDecorationsAndLights");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    const auto& editor = maker.editor();
    maker.selectTileDecoration({});
    maker.enterMeshDecorationTool();
    CHECK(!maker.placingTileDecoration() && !maker.placingMeshDecoration());
    CHECK(!maker.beginStroke({ 0, 5 }));
    maker.selectMeshDecoration("DecorationDesk");
    const auto cell = maker.previewCell({ 0, 5, 0 }, MakerSession::StrokeMode::Brush);
    CHECK(cell.has_value());
    if (!cell) return;
    const auto preview = maker.decorationPlacementPreviews(*cell);
    CHECK(preview.size() == 1);
    if (preview.empty()) return;
    CHECK(!maker.beginStroke({ 0, 5 }));
    CHECK(maker.placeMeshDecoration(*cell));
    CHECK(maker.placingMeshDecoration() && editor.decorations() == preview);
    CHECK(maker.selectDecoration(0));
    CHECK(!maker.placingMeshDecoration());
    CHECK(editor.selectedDecorationModel() == preview[0].model);
    maker.selectTile(TileType::Wall);
    maker.enterMeshDecorationTool();
    CHECK(editor.selectedDecorationIndex() == 0 && !maker.placingMeshDecoration());

    auto lit = preview[0];
    lit.rotationDegrees = { 15.0f, 30.0f, 45.0f };
    lit.scale = { 0.5f, 1.5f, 2.0f };
    lit.pointLight = Puzzle::Decoration::PointLight {
        .offset = { 0.75f, 0.0f, 1.5f }, .color = { 0.25f, 0.5f, 1.0f },
        .intensity = 4.0f, .range = 7.5f, .castsShadows = false,
        .shadowBias = 0.03125f, .shadowOpacity = 0.75f,
    };
    CHECK(maker.updateSelectedDecoration(lit));
    CHECK(maker.saveDraft(store, "Desk lamp") == MakerSession::SaveDraftResult::Saved);
    CHECK(!maker.hasUnsavedChanges());
    CHECK(maker.beginSelectedDecorationTransform());
    const auto revision = maker.editRevision();
    auto moved = lit;
    moved.position.x += 0.25f;
    CHECK(maker.previewSelectedDecorationTransform(moved));
    CHECK(maker.strokeActive() && maker.hasUnsavedChanges());
    CHECK(maker.endSelectedDecorationTransform(false));
    CHECK(editor.decorations()[0] == lit);
    CHECK(!maker.hasUnsavedChanges() && maker.editRevision() == revision);
    CHECK(maker.beginSelectedDecorationTransform());
    CHECK(maker.previewSelectedDecorationTransform(moved));
    moved.position.y += 0.5f;
    CHECK(maker.previewSelectedDecorationTransform(moved));
    CHECK(maker.endSelectedDecorationTransform());
    CHECK(maker.undo());
    CHECK(!maker.hasUnsavedChanges() && editor.decorations()[0] == lit);
    CHECK(maker.redo() && editor.decorations()[0] == moved);
    CHECK(maker.duplicateSelectedDecoration());
    CHECK(editor.decorations().size() == 2 && editor.selectedDecoration()->pointLight == lit.pointLight);
    CHECK(maker.deleteSelectedDecoration());
    CHECK(editor.decorations().size() == 1 && editor.decorations()[0] == moved);
    CHECK(maker.saveDraft(store, "Desk lamp", true) == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.loadDraft(store, "Desk lamp"));
    CHECK(loaded.editor().decorations() == editor.decorations());
    MakerSession recovered;
    CHECK(recovered.restoreRecovery(maker.recoverySnapshot()));
    CHECK(recovered.editor().decorations() == editor.decorations());
    const auto playable = loaded.buildPlaytestPuzzle();
    CHECK(playable && playable->decorations() == editor.decorations());
    auto invalid = moved;
    invalid.pointLight->range = 0.0f;
    CHECK(!maker.updateSelectedDecoration(invalid));
    CHECK(!maker.hasUnsavedChanges());
    maker.selectMeshDecoration(editor.selectedDecorationModel());
    maker.cancelMeshPlacement();
    CHECK(!maker.placeMeshDecoration(*cell) && editor.selectedDecorationModel() == moved.model);
    maker.selectTile(TileType::Wall);
    CHECK(!maker.placingMeshDecoration());
}

void testOverworldMeshDecorationsAndLights()
{
    TEST("makerOverworldMeshDecorationsAndLights");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession world;
    CHECK(world.newOverworldDraft(4, 3));
    world.selectTile(TileType::Wall);
    CHECK(world.beginStroke({ 4, 1 }) && world.endStroke());
    const auto east = world.overworldLayout().screens.back().id;
    world.selectMeshDecoration("DecorationDesk");
    const auto surface = world.previewCell({ 4, 1, 1 }, MakerSession::StrokeMode::Brush);
    CHECK((surface == GridPosition3 { 4, 1, 2 }));
    if (!surface) return;
    const auto preview = world.decorationPlacementPreviews(*surface);
    CHECK(preview.size() == 1 && preview[0].position == Vec3(4.5f, 1.5f, 2.0f));
    CHECK(world.placeMeshDecoration(*surface));
    CHECK(world.editor().decorations().empty());
    CHECK(world.overworldDefinition(east)->decorations.size() == 1);
    world.toggleFullOverworld();
    CHECK(!world.placeMeshDecoration(*surface) && world.decorationPlacementPreviews(*surface).empty());
    CHECK(world.selectOverworldScreen(east) && world.selectDecoration(0));
    auto lit = world.editor().decorations()[0];
    CHECK(lit.position == Vec3(0.5f, 1.5f, 2.0f));
    lit.pointLight.emplace();
    CHECK(world.updateSelectedDecoration(lit));
    CHECK(world.beginSelectedDecorationTransform());
    auto moved = lit;
    moved.position.x = 1.25f;
    CHECK(world.previewSelectedDecorationTransform(moved));
    moved.rotationDegrees.x = 20.0f;
    CHECK(world.previewSelectedDecorationTransform(moved));
    CHECK(world.saveDraft(store, "Lantern world") == MakerSession::SaveDraftResult::Saved);
    CHECK(!world.strokeActive() && world.overworldDefinition(east)->decorations[0] == moved);
    CHECK(world.undo() && world.overworldDefinition(east)->decorations[0] == lit);
    CHECK(world.redo() && !world.hasUnsavedChanges());
    const auto saved = store.loadOverworld("Lantern world");
    const auto screen = std::ranges::find(saved.definitions, east, &OverworldDefinitionOverride::screen);
    CHECK(screen != saved.definitions.end() && screen->definition.decorations == world.editor().decorations());

    CHECK(world.selectDecoration(0));
    CHECK(world.beginSelectedDecorationTransform());
    auto rotated = moved;
    rotated.rotationDegrees.z = 90.0f;
    CHECK(world.previewSelectedDecorationTransform(rotated));
    CHECK(world.selectOverworldScreen(1));
    CHECK(!world.strokeActive() && !world.editor().selectedDecoration());
    CHECK(world.overworldDefinition(east)->decorations[0] == rotated);
    CHECK(!world.previewSelectedDecorationTransform(lit));
    CHECK(world.undo() && world.overworldDefinition(east)->decorations[0] == moved);
    CHECK(world.redo() && world.editor().decorations().empty());
}

void testTileDecorationStrokesAndPersistence()
{
    TEST("makerTileDecorationStrokesAndPersistence");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newDraft(6, 4));
    maker.selectTileDecoration({ .style = TileDecorations::Style::Leaves,
        .layout = TileDecorations::Layout::Corner, .variant = 2, .quarterTurns = 1 });
    CHECK(maker.placingTileDecoration());
    CHECK(maker.editor().tool() == PuzzleEditor::Tool::TileDecorations);
    const auto surface = maker.previewCell({ 2, 1, 0 }, MakerSession::StrokeMode::Brush);
    CHECK((surface == GridPosition3 { 2, 1, 1 }));
    const auto preview = maker.decorationPlacementPreviews(*surface);
    CHECK(preview.size() == 1);
    if (preview.empty()) return;
    CHECK(preview.front().model == "TileDecorationLeavesCorner03");
    CHECK(preview.front().position == Vec3(2.5f, 1.5f, 1.0f));
    CHECK(preview.front().rotationDegrees.z == 90.0f);
    const auto revision = maker.editRevision();
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(maker.continueStroke(GridPosition { 3, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().decorations().size() == 3);
    CHECK(maker.hasUnsavedChanges() && maker.editRevision() > revision);
    CHECK(maker.undo());
    CHECK(maker.editor().decorations().empty());
    CHECK(maker.redo());
    CHECK(maker.editor().decorations().size() == 3);
    maker.rotateTile();
    CHECK(maker.editor().tileDecorationBrush().quarterTurns == 2);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.placingTileDecoration() && !maker.editor().placingDecoration());
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().decorations().size() == 2);
    CHECK(tileAt(maker, { 2, 1, 0 }) == TileType::Ground);
    maker.setTool(MakerSession::Tool::Paint);
    CHECK(maker.editor().placingDecoration());
    CHECK(maker.beginStroke({ 1, 1, 1 }, MakerSession::StrokeMode::Delete));
    CHECK(maker.endStroke());
    CHECK(maker.editor().decorations().size() == 1);
    const auto savedDecorations = maker.editor().decorations();
    CHECK(maker.saveDraft(store, "Decorated") == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.loadDraft(store, "Decorated"));
    CHECK(loaded.editor().decorations() == savedDecorations);
    MakerSession recovered;
    CHECK(recovered.restoreRecovery(maker.recoverySnapshot()));
    CHECK(recovered.editor().decorations() == savedDecorations);
    maker.selectTile(TileType::Wall);
    CHECK(!maker.placingTileDecoration());
    CHECK(maker.editor().tool() == PuzzleEditor::Tool::Tiles);
}

void testFencePaintingErasingAndSharedPosts()
{
    TEST("makerFencePaintingErasingAndSharedPosts");
    MakerSession maker;
    CHECK(maker.newDraft(6, 4));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.continueStroke(GridPosition { 3, 1 }));
    CHECK(maker.endStroke());
    maker.selectTileDecoration({ .style = TileDecorations::Style::Fence });
    CHECK(maker.decorationPlacementPreviews({ 1, 2, 1 }).empty());
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.continueStroke(GridPosition { 3, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().decorations().size() == 5);
    const auto allFences = maker.editor().decorations();
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(!maker.endStroke());
    CHECK(maker.editor().decorations() == allFences);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().decorations().size() == 3);
    CHECK(std::ranges::count_if(maker.editor().decorations(), [](const auto& decoration) {
        return TileDecorations::isFencePost(decoration.model);
    }) == 2);
    CHECK(tileAt(maker, { 2, 1, 1 }) == TileType::Wall);
    CHECK(maker.undo());
    CHECK(maker.editor().decorations() == allFences);
    CHECK(maker.redo());
    CHECK(maker.editor().decorations().size() == 3);
    maker.toggleLayerLock();
    CHECK(maker.beginStroke({ 3, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.editor().decorations().empty());
}

void testGroundFencePaintingAndErasingKeepsSharedPosts()
{
    TEST("makerGroundFencePaintingAndErasingKeepsSharedPosts");
    MakerSession maker;
    CHECK(maker.newDraft(6, 4));
    maker.selectTileDecoration({ .style = TileDecorations::Style::LogRail });
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(maker.continueStroke(GridPosition { 2, 1 }));
    CHECK(maker.continueStroke(GridPosition { 3, 1 }));
    CHECK(maker.endStroke());
    const auto count = [&](bool posts) {
        return std::ranges::count_if(maker.editor().decorations(), [&](const auto& decoration) {
            return posts ? TileDecorations::isFencePost(decoration.model)
                         : TileDecorations::isFenceSlats(decoration.model);
        });
    };
    // Three sections in one run share the posts between them.
    CHECK(count(false) == 3 && count(true) == 4);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.endStroke());
    // The neighbours keep their sections and the posts they stand on.
    CHECK(count(false) == 2 && count(true) == 4);
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(maker.endStroke());
    CHECK(count(false) == 1 && count(true) == 2);
}

void testEditingPlacedFencePieces()
{
    TEST("makerEditingPlacedFencePieces");
    MakerSession maker;
    CHECK(maker.newDraft(6, 4));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 2, 1 }) && maker.endStroke());
    const TileDecorations::Brush fence { .style = TileDecorations::Style::Fence };
    maker.selectTileDecoration(fence);
    CHECK(maker.beginStroke({ 2, 1 }) && maker.endStroke());
    maker.selectMeshDecoration("DecorationDesk");
    CHECK(maker.placeMeshDecoration({ 0, 0, 1 }));

    const auto& editor = maker.editor();
    const auto original = editor.decorations();
    const auto post = std::ranges::find_if(original, [](const auto& piece) {
        return TileDecorations::isFencePost(piece.model);
    });
    CHECK(post != original.end());
    if (post == original.end()) return;
    const auto index = static_cast<std::size_t>(post - original.begin());

    maker.selectTileDecoration(fence);
    maker.enterTileDecorationTool();
    CHECK(!maker.placingTileDecoration() && !editor.placingDecoration());
    CHECK(maker.decorationPlacementPreviews({ 2, 1, 2 }).empty());
    CHECK(!maker.beginStroke({ 2, 1 }));
    CHECK(!maker.beginStroke({ 2, 1, 1 }, MakerSession::StrokeMode::Delete));
    maker.selectLayer(0);
    maker.toggleLayerLock();
    CHECK(!maker.selectDecoration(index));
    maker.toggleLayerLock();
    maker.selectTileDecoration(fence);
    CHECK(maker.selectDecoration(index));
    CHECK(!maker.placingTileDecoration() && !editor.placingDecoration());
    maker.enterTileDecorationTool();
    CHECK(editor.selectedDecorationIndex() == index);

    auto edited = original;
    auto& piece = edited[index];
    CHECK(maker.beginSelectedDecorationTransform());
    piece.position.x += 0.25f;
    CHECK(maker.previewSelectedDecorationTransform(piece));
    piece.rotationDegrees.z += 45.0f;
    piece.scale = { 0.5f, 1.0f, 1.5f };
    CHECK(maker.previewSelectedDecorationTransform(piece));
    CHECK(maker.endSelectedDecorationTransform() && editor.decorations() == edited);
    CHECK(maker.undo() && editor.decorations() == original);
    CHECK(maker.redo() && editor.decorations() == edited);
    piece.pointLight.emplace();
    CHECK(maker.updateSelectedDecoration(piece) && editor.decorations() == edited);
    CHECK(maker.duplicateSelectedDecoration());
    auto copy = piece;
    copy.position.x += 0.25f;
    copy.position.y += 0.25f;
    CHECK(editor.selectedDecoration() && *editor.selectedDecoration() == copy);
    CHECK(maker.deleteSelectedDecoration() && editor.decorations() == edited);
    CHECK(!editor.selectedDecoration()); // The adjacent desk belongs to the mesh inspector.
    CHECK(maker.undo() && editor.selectedDecoration() && *editor.selectedDecoration() == copy);
    CHECK(maker.redo() && !editor.selectedDecoration());
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    CHECK(maker.saveDraft(store, "Fence lantern") == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.loadDraft(store, "Fence lantern") && loaded.editor().decorations() == edited);
    CHECK(maker.selectDecoration(index));
    maker.enterMeshDecorationTool();
    CHECK(!editor.selectedDecoration());
    maker.selectTileDecoration(fence);
    CHECK(maker.placingTileDecoration() && editor.placingDecoration());
}

void testDecorationPaintingAcrossOverworldNeighbors()
{
    TEST("makerDecorationPaintingAcrossOverworldNeighbors");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(4, 3));
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 4, 1 }));
    CHECK(maker.endStroke());
    const auto east = maker.overworldLayout().screens.back().id;
    maker.selectTileDecoration({ .style = TileDecorations::Style::Grass,
        .randomVariation = true });
    const auto brush = maker.editor().tileDecorationBrush();
    const auto surface = maker.previewCell({ 4, 1, 1 }, MakerSession::StrokeMode::Brush);
    CHECK((surface == GridPosition3 { 4, 1, 2 }));
    const auto previews = maker.decorationPlacementPreviews(*surface);
    CHECK(previews.size() == 1);
    if (previews.empty()) return;
    CHECK(maker.decorationPlacementPreviews(*surface) == previews);
    CHECK(maker.editor().tileDecorationBrush() == brush);
    CHECK(previews.front().position == Vec3(4.5f, 1.5f, 2.0f));
    CHECK(maker.beginStroke({ 4, 1 }));
    CHECK(maker.endStroke());
    const auto& placed = maker.overworldDefinition(east)->decorations;
    CHECK(placed.size() == 1);
    CHECK(placed.front().model == previews.front().model);
    CHECK(placed.front().position == Vec3(0.5f, 1.5f, 2.0f));
    CHECK(maker.editor().tileDecorationBrush().randomVariation);
    CHECK(maker.editor().tileDecorationBrush().variant != brush.variant);
    CHECK(!maker.beginStroke({ 8, 1 }));
    CHECK(maker.overworldLayout().screens.size() == 2);
    CHECK(maker.undo());
    CHECK(maker.overworldDefinition(east)->decorations.empty());
    CHECK(maker.redo());
    CHECK(maker.overworldDefinition(east)->decorations.size() == 1);
    CHECK(maker.selectOverworldScreen(east));
    maker.enterTileDecorationTool();
    CHECK(maker.selectDecoration(0));
    auto foliage = maker.editor().decorations()[0];
    foliage.position.x += 0.125f;
    foliage.rotationDegrees.z += 15.0f;
    foliage.scale = { 0.5f, 0.75f, 1.25f };
    foliage.pointLight.emplace();
    CHECK(maker.updateSelectedDecoration(foliage));
    CHECK(maker.overworldDefinition(east)->decorations[0] == foliage);
    CHECK(maker.saveDraft(store, "Decorated world") == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.newOverworldDraft(4, 3));
    CHECK(loaded.loadDraft(store, "Decorated world"));
    CHECK(loaded.overworldDefinition(east)->decorations ==
        maker.overworldDefinition(east)->decorations);
    CHECK(maker.selectOverworldScreen(1));
    maker.selectTileDecoration(brush);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 4, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.overworldDefinition(east)->decorations.empty());
    CHECK(tileAt(*maker.overworldDefinition(east), { 0, 1, 1 }) == TileType::Wall);
}

void testBulkTerrainVariations()
{
    TEST("makerBulkTerrainVariations");
    using Target = MakerSession::VariationTarget;
    MakerSession maker;
    CHECK(maker.newDraft(8, 4));
    const auto initial = maker.editor().documentDefinition();
    const auto revision = maker.editRevision();
    CHECK(!maker.randomizeVariations(Target::Fences, 12345U));
    CHECK(maker.status() == "No fences to randomize.");
    CHECK(!maker.canUndo() && maker.editRevision() == revision);

    maker.selectTile(TileType::CliffWall);
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(maker.continueStroke(GridPosition { 5, 1 }));
    const auto painted = maker.editor().documentDefinition();
    CHECK(maker.randomizeVariations(Target::Walls, 12345U));
    CHECK(!maker.strokeActive() && maker.hasUnsavedChanges());
    const auto walls = maker.editor().documentDefinition();
    CHECK(walls.layers[0] == painted.layers[0] && walls != painted);
    for (int x = 1; x <= 5; ++x) CHECK(tileTypeIsCliffWall(tileAt(maker, { x, 1, 1 })));
    CHECK(maker.undo() && maker.editor().documentDefinition() == painted);
    CHECK(maker.undo() && maker.editor().documentDefinition() == initial);
    CHECK(maker.redo() && maker.redo() && maker.editor().documentDefinition() == walls);

    maker.toggleLayerLock();
    CHECK(maker.editor().layerLocked() && maker.editor().activeLayer() == 1);
    CHECK(maker.randomizeVariations(Target::Rocks, 12345U));
    const auto ground = maker.editor().documentDefinition();
    CHECK(ground.layers[0] != walls.layers[0] && ground.layers[1] == walls.layers[1]);
    const auto changedRevision = maker.editRevision();
    CHECK(!maker.randomizeVariations(Target::Rocks, 12345U));
    CHECK(maker.editRevision() == changedRevision && maker.status() == "Ground rock choices are unchanged.");
    CHECK(maker.undo() && maker.editor().documentDefinition() == walls);
}

void testBulkFenceVariationsOnCurrentOverworldScreen()
{
    TEST("makerBulkFenceVariationsOnCurrentOverworldScreen");
    using Target = MakerSession::VariationTarget;
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    MakerSession maker;
    CHECK(maker.newOverworldDraft(6, 4));
    // Paint a fence on each side of the screen boundary.
    maker.selectTile(TileType::Wall);
    CHECK(maker.beginStroke({ 4, 1 }));
    CHECK(maker.continueStroke(GridPosition { 7, 1 }) && maker.endStroke());
    maker.selectTileDecoration({ .style = TileDecorations::Style::Fence });
    CHECK(maker.beginStroke({ 4, 1 }));
    CHECK(maker.continueStroke(GridPosition { 7, 1 }) && maker.endStroke());
    const auto west = maker.currentScreenId();
    const auto east = maker.overworldLayout().screens.back().id;
    const auto neighbor = *maker.overworldDefinition(west);
    CHECK(west != east && !neighbor.decorations.empty());
    CHECK(maker.selectOverworldScreen(east));
    const auto before = *maker.overworldDefinition(east);
    CHECK(!before.decorations.empty());
    CHECK(maker.saveDraft(store, "Fence variations") == MakerSession::SaveDraftResult::Saved);
    CHECK(maker.randomizeVariations(Target::Fences, 12345U));
    const auto edited = *maker.overworldDefinition(east);
    CHECK(edited.decorations != before.decorations && edited.layers == before.layers);
    CHECK(*maker.overworldDefinition(west) == neighbor);
    CHECK(maker.hasUnsavedChanges() && maker.editor().documentDefinition() == edited);
    CHECK(maker.undo() && !maker.hasUnsavedChanges() && *maker.overworldDefinition(east) == before);
    CHECK(maker.redo() && *maker.overworldDefinition(east) == edited);
    CHECK(maker.saveDraft(store, "Fence variations", true) == MakerSession::SaveDraftResult::Saved);
    MakerSession loaded;
    CHECK(loaded.newOverworldDraft(6, 4) && loaded.loadDraft(store, "Fence variations"));
    CHECK(*loaded.overworldDefinition(east) == edited && *loaded.overworldDefinition(west) == neighbor);
}

void testRandomTileMeshStrokesKeepRotationAndHistory()
{
    TEST("makerRandomTileMeshStrokesKeepRotationAndHistory");
    MakerSession maker;
    CHECK(maker.newDraft(8, 4));
    maker.selectTile(TileType::WallStone03);
    maker.rotateTile();
    maker.rotateTile();
    maker.setRandomTileVariation(true);
    CHECK(maker.randomTileVariation());
    const auto first = maker.editor().selectedTile();
    CHECK(first == TileType::WallStone03);
    CHECK(maker.beginStroke({ 1, 1 }));
    CHECK(tileAt(maker, { 1, 1, 1 }) == first);
    const auto second = maker.editor().selectedTile();
    CHECK(second != first && tileTypeIsWall(second));
    CHECK(maker.continueStroke(GridPosition { 2, 1 }));
    CHECK(tileAt(maker, { 2, 1, 1 }) == second);
    const auto third = maker.editor().selectedTile();
    CHECK(third != second && tileTypeIsWall(third));
    CHECK(maker.continueStroke(GridPosition { 3, 1 }));
    CHECK(tileAt(maker, { 3, 1, 1 }) == third);
    CHECK(maker.endStroke());
    for (int x = 1; x <= 3; ++x)
        CHECK(maker.editor().tileRotationQuarterTurns({ x, 1, 1 }) == 2);
    CHECK(maker.editor().selectedTileQuarterTurns() == 2);
    const auto painted = maker.editor().documentDefinition();
    const auto next = maker.editor().selectedTile();
    CHECK(maker.undo());
    for (int x = 1; x <= 3; ++x)
        CHECK(tileAt(maker, { x, 1, 1 }) == TileType::Air);
    CHECK(maker.redo());
    CHECK(maker.editor().documentDefinition() == painted);
    CHECK(maker.randomTileVariation() && maker.editor().selectedTile() == next);
    maker.rotateTile();
    CHECK(maker.randomTileVariation() && maker.editor().selectedTileQuarterTurns() == 3);
    maker.selectTile(TileType::WallStone02);
    CHECK(!maker.randomTileVariation());
    maker.setRandomTileVariation(true);
    CHECK(maker.pickTile({ 1, 1, 1 }));
    CHECK(!maker.randomTileVariation());
    maker.setRandomTileVariation(true);
    CHECK(maker.selectRecentTile(0));
    CHECK(!maker.randomTileVariation());
}

void testRandomTileMeshEligibilityAndNoOpPlacement()
{
    TEST("makerRandomTileMeshEligibilityAndNoOpPlacement");
    MakerSession maker;
    CHECK(maker.newDraft(5, 4));
    for (const auto tile : { TileType::Rogue, TileType::ConveyorUp,
             TileType::RotatorClockwise, TileType::WardrobeKnight,
             TileType::BeamEmitterGreenNorth, TileType::Rock }) {
        maker.selectTile(tile);
        maker.setRandomTileVariation(true);
        CHECK(!maker.randomTileVariation());
    }
    maker.selectTile(TileType::CliffWall02);
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.endStroke());
    maker.setRandomTileVariation(true);
    const auto next = maker.editor().selectedTile();
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(!maker.endStroke());
    CHECK(maker.editor().selectedTile() == next);
    CHECK(!maker.beginStroke({ -1, 1 }));
    CHECK(maker.editor().selectedTile() == next);
    maker.setTool(MakerSession::Tool::Erase);
    CHECK(maker.beginStroke({ 2, 1 }));
    CHECK(maker.endStroke());
    CHECK(maker.randomTileVariation() && maker.editor().selectedTile() == next);
    maker.selectTileDecoration({});
    CHECK(!maker.randomTileVariation());
}

void testRandomTileMeshRegionTools()
{
    TEST("makerRandomTileMeshRegionTools");
    MakerSession maker;
    CHECK(maker.newDraft(6, 4));
    maker.selectTile(TileType::GroundRock02);
    maker.rotateTile();
    maker.setRandomTileVariation(true);
    maker.setTool(MakerSession::Tool::SelectArea);
    CHECK(maker.selectArea({ 1, 1, 1 }, { 3, 1, 1 }));
    const auto first = maker.editor().selectedTile();
    CHECK(maker.fillSelection());
    CHECK(tileAt(maker, { 1, 1, 1 }) == first);
    CHECK(tileAt(maker, { 1, 1, 1 }) != tileAt(maker, { 2, 1, 1 }));
    CHECK(tileAt(maker, { 2, 1, 1 }) != tileAt(maker, { 3, 1, 1 }));
    for (int x = 1; x <= 3; ++x)
        CHECK(maker.editor().tileRotationQuarterTurns({ x, 1, 1 }) == 1);
    CHECK(maker.undo());
    CHECK(tileAt(maker, { 1, 1, 1 }) == TileType::Air);
    CHECK(tileAt(maker, { 3, 1, 1 }) == TileType::Air);

    maker.selectTile(TileType::Wall);
    maker.setTool(MakerSession::Tool::Paint);
    CHECK(maker.beginStroke({ 2, 0 }));
    CHECK(maker.continueStroke(GridPosition { 2, 3 }));
    CHECK(maker.endStroke());
    maker.selectTile(TileType::CliffWall);
    maker.setRandomTileVariation(true);
    maker.setTool(MakerSession::Tool::FloodFill);
    CHECK(maker.floodFill({ 0, 0, 1 }));
    bool firstMesh = false;
    bool secondMesh = false;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 2; ++x) {
            const auto tile = tileAt(maker, { x, y, 1 });
            CHECK(tileTypeIsCliffWall(tile));
            firstMesh |= tile == TileType::CliffWall;
            secondMesh |= tile == TileType::CliffWall02;
        }
        CHECK(tileAt(maker, { 2, y, 1 }) == TileType::Wall);
        CHECK(tileAt(maker, { 3, y, 1 }) == TileType::Air);
    }
    CHECK(firstMesh && secondMesh);
    CHECK(maker.undo());
    CHECK(tileAt(maker, { 0, 0, 1 }) == TileType::Air);
    CHECK(tileAt(maker, { 2, 0, 1 }) == TileType::Wall);
}

void testRandomTileMeshesAcrossOverworldScreens()
{
    TEST("makerRandomTileMeshesAcrossOverworldScreens");
    MakerSession maker;
    CHECK(maker.newOverworldDraft(4, 3));
    maker.selectTile(TileType::WallStone02);
    maker.rotateTile();
    maker.setRandomTileVariation(true);
    const auto first = maker.editor().selectedTile();
    CHECK(maker.beginStroke({ 4, 1 }));
    const auto next = maker.editor().selectedTile();
    CHECK(next != first && maker.editor().selectedTileQuarterTurns() == 1);
    CHECK(maker.continueStroke(GridPosition { 5, 1 }));
    CHECK(maker.endStroke());
    const auto east = maker.overworldLayout().screens.back().id;
    const auto* definition = maker.overworldDefinition(east);
    CHECK(definition != nullptr);
    if (!definition) return;
    CHECK(tileAt(*definition, { 0, 1, 1 }) == first);
    CHECK(tileAt(*definition, { 1, 1, 1 }) == next);
    CHECK(definition->tileRotations.size() == 2);
    CHECK(std::ranges::all_of(definition->tileRotations, [](const auto& rotation) {
        return rotation.quarterTurns == 1;
    }));
    CHECK(maker.randomTileVariation());
    CHECK(maker.undo());
    CHECK(maker.overworldLayout().screens.size() == 1);
    CHECK(maker.redo());
    CHECK(tileAt(*maker.overworldDefinition(east), { 0, 1, 1 }) == first);
    CHECK(tileAt(*maker.overworldDefinition(east), { 1, 1, 1 }) == next);
}

void testResizeDraftAcceptsEmptyEdgesAndExistingLargeBoards()
{
    TEST("makerResizeDraftAcceptsEmptyEdgesAndExistingLargeBoards");
    TemporaryDraftDirectory directory;
    MakerDraftStore store(directory.root);
    constexpr auto wide = MakerSession::maxDraftDimension + 3;
    Puzzle::Definition draft { .layers = {
        { std::string(wide, tileTypeToChar(TileType::Air)) },
        { std::string(wide, tileTypeToChar(TileType::Air)) },
    } };
    draft.layers[0][0][0] = tileTypeToChar(TileType::Ground);
    store.save("Wide", draft);
    MakerSession maker;
    CHECK(maker.loadDraft(store, "Wide"));
    CHECK(!maker.resizeDraft(wide + 1, 1, true));
    CHECK(maker.resizeDraft(wide, 2));
    CHECK(maker.editor().documentWidth() == wide);
    CHECK(maker.editor().documentHeight() == 2);
    CHECK(maker.undo());
    CHECK(maker.resizeTileLossCount(1, 1) == 0);
    CHECK(maker.resizeDraft(1, 1));
    CHECK(tileAt(maker, { 0, 0, 0 }) == TileType::Ground);
    CHECK(maker.editor().documentWidth() == 1);
}

} // namespace

int main()
{
    testPaintingAcrossOverworldSeam();
    testVisibleOverworldScreenBoundaries();
    testElevatorShaftProjectionAndPicking();
    testOverworldLorekeeperAndMetadata();
    testPuzzleLecternAndWardrobe();
    testLevelTypeAndBakedIslands();
    testLockedOverworldLayerDoesNotFallBackInNeighbors();
    testPuzzleSelectorAttachmentsAndUnlockLinks();
    testOverworldPortalsPairAcrossScreens();
    testRecoverArchivedOverworldScreens();
    testRepositoryScreenArchiveSurvivesHistoryAndEditing();
    testRestoreScreenIntoChangedMap();
    testPuzzleProblemsFollowLiveEdits();
    testProblemsCheckPortalMetadataAndSelectorPrerequisites();
    testWiringProblemsStayOnTheirOverworldScreen();
    testWiringProblemsFollowConnectionEdits();
    testStarterIsIndependent();
    testStrokeClipsAndGroups();
    testBrushAndLayerChanges();
    testRectangleEditingAndClipboard();
    testFloodFillKeepsBoundariesAndRollsBackInvalidBrush();
    testAreaClipboardKeepsInternalDeviceWiring();
    testOverworldClipboardAndSelectorCleanup();
    testShortcutStrokesUseThePickedLayerAndStayUndoable();
    testShortcutMoveValidatesBoundsAndCancelsWithoutChangingDraft();
    testShortcutEyedropperAndRecentTileSelection();
    testEraseVisitsCoveredCellOnce();
    testRejectedPaintReportsPlacementRule();
    testPlacementHintsMatchPainting();
    testPlayableFenceBrush();
    testPlaytestSnapshotsUnsavedDraft();
    testPlaytestSolveKeepsEditorHistory();
    testPlaytestReportsInvalidDraft();
    testMakerPuzzleTiles();
    testSaveAndLoadIncompleteDraft();
    testRecoverDraftsKeepsSavedIdentityAndActiveScreen();
    testDeletingSavedDraftKeepsTheWorkingBoard();
    testBoardCameraAnglesFollowTheDraft();
    testMakerLightingFollowsTheDraft();
    testMakerWaterLookFollowsTheDraft();
    testMakerWeatherFollowsTheDraft();
    testMakerZoomFollowsTheDraft();
    testMakerGroundMapsAndMaskStrokes();
    testMakerFillsAndPicksGroundTextures();
    testMakerOverworldBlendMaskSeam();
    testMakerClonesNamedMaskOnFirstStroke();
    testMakerWorldSaveRefreshesEveryLinkedScreen();
    testSaveCollisionPreservesDraftAndHistory();
    testNewDraftStartsWithBlankBoardAndHistory();
    testNewDraftValidatesDimensionsBeforeReplacingBoard();
    testResizeDraftPreservesTilesAndHistory();
    testResizeDraftReportsAndRestoresCroppedTiles();
    testResizeDraftFromEachSide();
    testResizeDraftAcceptsEmptyEdgesAndExistingLargeBoards();
    testNativeLayerEditingAndDeletion();
    testNativeDeviceProperties();
    testInspectPlacedTileVariants();
    testInspectFencesAndSelectors();
    testOverworldLayersKeepComponentsAndReferencesAligned();
    testConnectDeviceAndPreserveExistingDrivers();
    testButtonFansOutToPistonsAndDisconnectsTheSelectedEndpoint();
    testConnectPortalsAndMovableObjects();
    testConnectKeepsLegacyExplicitEdges();
    testRecolorLinkGroupsPreservesNamespacesAndExplicitWires();
    testEverySignalSourceConnectsToEveryDeviceInEitherOrder();
    testCoveredConnectionUsesTheRequestedEndpoint();
    testConnectedStoneCombinationsMoveInPlaytest();
    testMakerAutomaticElevator();
    testMakerOverworldElevatorRoute();
    testRemainingMovablesFollowConnectedRock();
    testPortalFacingsPairAndCrossInEitherOrder();
    testMeshDecorationsAndLights();
    testOverworldMeshDecorationsAndLights();
    testTileDecorationStrokesAndPersistence();
    testFencePaintingErasingAndSharedPosts();
    testGroundFencePaintingAndErasingKeepsSharedPosts();
    testEditingPlacedFencePieces();
    testDecorationPaintingAcrossOverworldNeighbors();
    testBulkTerrainVariations();
    testBulkFenceVariationsOnCurrentOverworldScreen();
    testRandomTileMeshStrokesKeepRotationAndHistory();
    testRandomTileMeshEligibilityAndNoOpPlacement();
    testRandomTileMeshRegionTools();
    testRandomTileMeshesAcrossOverworldScreens();
    if (failures != 0) {
        std::cerr << "MakerSessionTests: " << failures << " failures of " << checks << " checks\n";
        return 1;
    }
    std::cout << "MakerSessionTests: " << checks << " checks passed\n";
    return 0;
}
