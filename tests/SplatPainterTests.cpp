// Headless tests for the ground paint session: which puzzle a document maps
// to, loading and saving maps, stroke-level undo, and the failure modes the
// editor reports rather than silently swallowing.

#include "TestHarness.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/ContentPipeline.hpp"
#include "engine/SplatPainter.hpp"
#include "engine/render/ImageData.hpp"
#include "engine/render/CompressedTextureArtifact.hpp"
#include "engine/render/PngWriter.hpp"
#include "engine/render/TextureSourceLoader.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>

namespace {

using namespace sokoban;

class TemporaryDirectory {
public:
    TemporaryDirectory()
        : path_(std::filesystem::temp_directory_path() /
              ("sokoban_painter_test_" +
                  std::to_string(std::chrono::steady_clock::now()
                          .time_since_epoch()
                          .count())))
    {
        std::filesystem::create_directories(path_);
    }
    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    [[nodiscard]] const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

const AssetManifest& testManifest()
{
    static const AssetManifest manifest = AssetManifest::parse(R"json({
      "format": 1,
      "textures": [
        { "name": "GroundGrass", "path": "custom/textures/grass.png" },
        { "name": "GroundRock", "path": "custom/textures/rock.png" },
        { "name": "GroundSplatMap", "path": "custom/textures/splat.png" },
        { "name": "GroundSplatMapPuzzle7",
          "path": "custom/textures/GroundSplatMapPuzzle7.png",
          "filter": "linear", "colorSpace": "linear" },
        { "name": "GroundSplatMapOverworld7",
          "path": "custom/textures/ground_splat_overworld_7.png",
          "filter": "linear", "colorSpace": "linear" }
      ],
      "models": [
        { "name": "Hero", "path": "h.glb", "geometry": "skinned", "role": "player" }
      ],
      "animations": [
        { "name": "Idle", "path": "a.glb", "role": "player-idle" },
        { "name": "Move", "path": "a.glb", "role": "player-move" },
        { "name": "Push", "path": "a.glb", "role": "player-push" },
        { "name": "Death", "path": "a.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" }
      ]
    })json");
    return manifest;
}

[[nodiscard]] SplatPainter::OpenRequest requestFor(
    const TemporaryDirectory& directory,
    const std::string& documentPath,
    uint32_t wide = 13,
    uint32_t high = 7)
{
    return {
        .documentPath = directory.path() / documentPath,
        .boardTilesWide = wide,
        .boardTilesHigh = high,
        .sourceAssetRoot = directory.path() / "assets",
        .runtimeAssetRoot = directory.path() / "staged",
    };
}

const SplatCanvas::Brush solidWhite {
    .radiusTiles = 1.0f,
    .hardness = 1.0f,
    .opacity = 1.0f,
    .color = SplatCanvas::BrushColor::White,
};

void writeBytes(
    const std::filesystem::path& path,
    const std::vector<std::byte>& bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
}

std::vector<char> readBytes(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>() };
}

AssetManifest tiledManifest()
{
    AssetManifest manifest = testManifest();
    for (int index = 0; index < 8; ++index) {
        (void)manifest.addTexture({
            .name = "TiledMap" + std::to_string(index),
            .path = "custom/textures/tiled_" + std::to_string(index) + ".png",
        });
    }
    return manifest;
}

SplatPainter::OpenRequest tiledRequest(const TemporaryDirectory& directory)
{
    SplatPainter::OpenRequest request =
        requestFor(directory, "puzzles/puzzle7.scr", 4, 3);
    // Right, down, lower-right, left, up, upper-left, upper-right, lower-left.
    const Vec2 origins[] {
        { 4, 0 }, { 0, 3 }, { 4, 3 }, { -4, 0 },
        { 0, -3 }, { -4, -3 }, { 4, -3 }, { -4, 3 },
    };
    for (std::size_t index = 0; index < std::size(origins); ++index) {
        request.tiledMaps.push_back({
            .textureName = "TiledMap" + std::to_string(index),
            .originTiles = origins[index],
        });
    }
    return request;
}

bool matchesContinuousCanvas(const SplatPainter& painter,
    const SplatPainter::OpenRequest& request, const SplatCanvas& reference)
{
    for (std::size_t index = 0; index < painter.mapCount(); ++index) {
        const Vec2 origin = index == 0 ? Vec2 {} :
            request.tiledMaps[index - 1].originTiles;
        const auto startX = static_cast<uint32_t>(
            (origin.x + 4) * SplatCanvas::texelsPerTile);
        const auto startY = static_cast<uint32_t>(
            (origin.y + 3) * SplatCanvas::texelsPerTile);
        const SplatCanvas& map = painter.mapCanvas(index);
        for (uint32_t y = 0; y < map.height(); ++y) {
            for (uint32_t x = 0; x < map.width(); ++x) {
                for (uint32_t layer = 0; layer < SplatCanvas::layerCount; ++layer) {
                    if (map.weightAt(x, y, layer) !=
                        reference.weightAt(startX + x, startY + y, layer)) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

void testTiledSpilloverMatchesAContinuousCanvas()
{
    TEST("tiledSpilloverMatchesAContinuousCanvas");
    const TemporaryDirectory directory;
    const AssetManifest manifest = tiledManifest();
    const SplatPainter::OpenRequest request = tiledRequest(directory);
    const Vec2 positions[] {
        { 4, 1.5f }, { 2, 3 }, { 4, 3 }, { 0, 0 }, { -0.5f, 1.5f }, { 2, 1.5f },
    };
    for (std::size_t scenario = 0; scenario < std::size(positions); ++scenario) {
        SplatPainter painter;
        CHECK(painter.open(request, manifest));
        CHECK(painter.mapCount() == 9);
        CHECK(painter.mapTexture(0) == painter.texture());
        CHECK(&painter.mapCanvas(0) == &painter.canvas());
        CHECK(painter.mapTexture(1) == manifest.findTextureIdByName("TiledMap0"));
        painter.brush() = solidWhite;
        painter.brush().radiusTiles = scenario == 5 ? 6.0f : 0.75f;
        painter.brush().hardness = 0.4f;
        SplatCanvas reference = SplatCanvas::createForBoard(12, 9);
        CHECK(reference.stamp(positions[scenario] + Vec2 { 4, 3 }, painter.brush()));
        const uint64_t revision = painter.revision();
        CHECK(painter.beginStroke(positions[scenario]));
        painter.endStroke();
        // One event bumps the revision once even when it changes nine maps.
        CHECK(painter.revision() == revision + 1);
        CHECK(matchesContinuousCanvas(painter, request, reference));
        CHECK(painter.undoDepth() == 1);
        if (scenario == 0) {
            const uint32_t y = 3 * SplatCanvas::texelsPerTile / 2;
            CHECK(painter.canvas().weightAt(painter.canvas().width() - 1, y) > 0);
            CHECK(painter.mapCanvas(1).weightAt(0, y) > 0);
            // Spillover reaches the distinct right-hand image; it never wraps
            // around onto the active map's far edge.
            CHECK(painter.canvas().weightAt(0, y) == 0);
        }
    }
}

void testTiledStrokesKeepOpacityAndUndoTogether()
{
    TEST("tiledStrokesKeepOpacityAndUndoTogether");
    const TemporaryDirectory directory;
    const SplatPainter::OpenRequest request = tiledRequest(directory);
    SplatPainter painter;
    CHECK(painter.open(request, tiledManifest()));
    painter.brush() = solidWhite;
    painter.brush().radiusTiles = 1.3f;
    painter.brush().hardness = 0.35f;
    painter.brush().opacity = 0.4f;
    const Vec2 samples[] { { -2, 1.5f }, { 2, 1.5f }, { 6, 1.5f }, { 4, 3.5f } };
    SplatCanvas reference = SplatCanvas::createForBoard(12, 9);
    reference.beginStroke();
    // The same path as the painter's, in one canvas.
    SplatStroke path(painter.brush(), 1);
    const auto paint = [&](const SplatDab& dab) {
        (void)reference.stampDab(dab.movedBy({ 4, 3 }), painter.brush());
    };
    path.moveTo(samples[0], paint);
    CHECK(painter.beginStroke(samples[0]));
    for (std::size_t index = 1; index < std::size(samples); ++index) {
        CHECK(painter.paintTo(samples[index]));
        path.moveTo(samples[index], paint);
    }
    const uint64_t revision = painter.revision();
    for (int repeat = 0; repeat < 30; ++repeat) {
        CHECK(!painter.paintTo(samples[3]));
    }
    CHECK(painter.revision() == revision);
    painter.endStroke();
    path.lift(paint);
    reference.endStroke();
    CHECK(painter.lastStrokeEnd() == samples[3]);
    CHECK(matchesContinuousCanvas(painter, request, reference));
    for (std::size_t index = 0; index < painter.mapCount(); ++index) {
        const auto& map = painter.mapCanvas(index);
        for (uint32_t y = 0; y < map.height(); ++y) {
            for (uint32_t x = 0; x < map.width(); ++x) CHECK(map.weightAt(x, y) <= 102);
        }
    }
    CHECK(painter.undoDepth() == 1);
    CHECK(painter.save());
    CHECK(!painter.dirty());
    CHECK(painter.undo());
    CHECK(painter.dirty());
    CHECK(painter.undoDepth() == 0);
    CHECK(matchesContinuousCanvas(painter, request, SplatCanvas::createForBoard(12, 9)));
    CHECK(painter.redoDepth() == 1 && painter.redo());
    CHECK(painter.undoDepth() == 1 && painter.redoDepth() == 0 && !painter.redo());
    CHECK(matchesContinuousCanvas(painter, request, reference));
    CHECK(painter.undo());
    // Another stroke leaves nothing to redo.
    painter.brush().tool = SplatBrush::Tool::Fill;
    painter.brush().opacity = 1.0f;
    CHECK(painter.beginStroke({ 6, 1.5f }));
    CHECK(!painter.paintTo({ 1, 1.5f }));
    painter.endStroke();
    CHECK(painter.redoDepth() == 0);
    // A fill stays in the map it began in.
    CHECK(painter.pickColor({ 1, 1.5f }) && painter.brush().color == SplatBrush::Color::Black);
    CHECK(painter.pickColor({ 6, 1.5f }) && painter.brush().color == SplatBrush::Color::White);
    CHECK(!painter.pickColor({ 100, 1.5f }));
    CHECK(painter.undo());
    CHECK(matchesContinuousCanvas(painter, request, SplatCanvas::createForBoard(12, 9)));
    CHECK(painter.save());
    // Every affected neighbour is saved again after undo, not only the main map.
    const auto restored = SplatCanvas::fromImage(loadRgbaImage(
        request.sourceAssetRoot / "custom/textures/tiled_0.png"));
    CHECK(restored.has_value());
    CHECK(restored && restored->weights() ==
        SplatCanvas::createForBoard(4, 3).weights());
}

void testTiledSaveWritesChangedMapsAndRetriesPublication()
{
    TEST("tiledSaveWritesChangedMapsAndRetriesPublication");
    // Failure in either tree can happen after earlier maps were written. All
    // changed canvases must remain available for a retry and for undo.
    for (bool failRuntime : { false, true }) {
        const TemporaryDirectory directory;
        const SplatPainter::OpenRequest request = tiledRequest(directory);
        const std::filesystem::path untouched = request.sourceAssetRoot /
            "custom/textures/tiled_1.png";
        std::filesystem::create_directories(untouched.parent_path());
        writeGrayscalePng(untouched, 4 * SplatCanvas::texelsPerTile,
            3 * SplatCanvas::texelsPerTile,
            std::vector<uint8_t>(12 * SplatCanvas::texelsPerTile *
                SplatCanvas::texelsPerTile, 77));
        const std::vector<char> untouchedBytes = readBytes(untouched);
        SplatPainter painter;
        CHECK(painter.open(request, tiledManifest()));
        CHECK(painter.mapCanvas(2).weightAt(0, 0) == 77);
        painter.brush() = solidWhite;
        // Begin outside the active map; only the neighbour receives paint.
        CHECK(painter.beginStroke({ 6, 1.5f }));
        const std::filesystem::path obstruction =
            (failRuntime ? request.runtimeAssetRoot : request.sourceAssetRoot) /
            "custom/textures/tiled_0.png";
        std::filesystem::create_directories(obstruction);
        std::ofstream(obstruction / "obstruction") << "x";
        CHECK(!painter.save());
        CHECK(painter.dirty());
        CHECK(painter.strokeInProgress());
        CHECK(painter.mapCanvas(1).weightAt(
            2 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile / 2) == 255);
        std::filesystem::remove_all(obstruction);
        CHECK(painter.save());
        CHECK(!painter.dirty());
        for (const std::string& relative : {
                 std::string("custom/textures/GroundSplatMapPuzzle7.png"),
                 std::string("custom/textures/tiled_0.png") }) {
            CHECK(!readBytes(request.sourceAssetRoot / relative).empty());
            CHECK(readBytes(request.sourceAssetRoot / relative) ==
                readBytes(request.runtimeAssetRoot / relative));
        }
        CHECK(readBytes(untouched) == untouchedBytes);
        CHECK(!std::filesystem::exists(request.runtimeAssetRoot /
            "custom/textures/tiled_1.png"));
        CHECK(!std::filesystem::exists(request.sourceAssetRoot /
            "custom/textures/tiled_2.png"));
        painter.endStroke();
        CHECK(painter.undoDepth() == 1);
        CHECK(painter.undo());
        CHECK(painter.dirty());
        CHECK(painter.mapCanvas(1).weightAt(
            2 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile / 2) == 0);
        CHECK(painter.save());
    }
}

void testTiledOpenRejectsAmbiguousTargets()
{
    TEST("tiledOpenRejectsAmbiguousTargets");
    const TemporaryDirectory directory;
    AssetManifest manifest = tiledManifest();
    (void)manifest.addTexture({
        .name = "AliasForMain",
        .path = "custom/textures/nested/../GroundSplatMapPuzzle7.png",
    });
    const SplatPainter::OpenRequest::TiledMap invalid[] {
        { "GroundSplatMapPuzzle7", { 4, 0 } },
        { "AliasForMain", { 4, 0 } },
        { "MissingMap", { 4, 0 } },
        { "TiledMap0", { 0, 0 } },
        { "TiledMap0", { 3, 0 } },
        { "TiledMap0", { std::numeric_limits<float>::quiet_NaN(), 0 } },
    };
    SplatPainter painter;
    for (const auto& target : invalid) {
        SplatPainter::OpenRequest request =
            requestFor(directory, "puzzles/puzzle7.scr", 4, 3);
        request.tiledMaps.push_back(target);
        CHECK(!painter.open(request, manifest));
        CHECK(!painter.active());
        CHECK(painter.mapCount() == 0);
        CHECK(!painter.status().empty());
    }
    CHECK(!std::filesystem::exists(directory.path() / "assets"));
}

void testTiledNoOpsAndResizeClearAllHistory()
{
    TEST("tiledNoOpsAndResizeClearAllHistory");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(tiledRequest(directory), tiledManifest()));
    painter.brush() = solidWhite;
    const uint64_t revision = painter.revision();
    CHECK(!painter.beginStroke({ 30, 30 }));
    painter.endStroke();
    CHECK(painter.undoDepth() == 0);
    CHECK(!painter.dirty());
    CHECK(painter.revision() == revision);
    CHECK(painter.beginStroke({ 4, 3 }));
    painter.endStroke();
    CHECK(painter.undoDepth() == 1);
    CHECK(painter.beginStroke({ 0, 0 }));
    CHECK(painter.followBoardResize(5, 4));
    CHECK(!painter.strokeInProgress());
    CHECK(painter.undoDepth() == 0);
    CHECK(!painter.undo());
    for (std::size_t index = 0; index < painter.mapCount(); ++index) {
        CHECK(painter.mapCanvas(index).width() == 5 * SplatCanvas::texelsPerTile);
        CHECK(painter.mapCanvas(index).height() == 4 * SplatCanvas::texelsPerTile);
        CHECK(!painter.mapCanvas(index).strokeActive());
    }
    CHECK(!painter.followBoardResize(5, 4));
    painter.close();
    CHECK(painter.mapCount() == 0);
    CHECK(painter.canvas().empty());
    CHECK(!painter.dirty());
    CHECK(painter.open(requestFor(directory, "puzzles/puzzle7.scr", 4, 3), testManifest()));
    CHECK(painter.mapCount() == 1);
    CHECK(!painter.dirty());
    CHECK(painter.beginStroke({ 4, 1.5f }));
    painter.endStroke();
    CHECK(painter.canvas().weightAt(0, 3 * SplatCanvas::texelsPerTile / 2) == 0);
}

void testPuzzlePathParsing()
{
    TEST("puzzlePathParsing");
    const auto parse = [](const char* path) {
        return puzzleIdFromPath(std::filesystem::path(path));
    };

    const std::optional<PuzzleId> ok = parse("campaign/puzzles/puzzle7.scr");
    CHECK(ok.has_value());
    CHECK(ok && ok->value == 7);

    const std::optional<PuzzleId> deep =
        parse("/a/b/c/campaign/puzzles/puzzle123.scr");
    CHECK(deep && deep->value == 123);

    CHECK(!parse("campaign/puzzles/draft.scr"));
    CHECK(!parse("campaign/scratch/puzzle1.scr"));
    CHECK(!parse("campaign/puzzles/puzzle1.txt"));
    CHECK(!parse("campaign/puzzles/puzzle02.scr"));
    CHECK(!parse("campaign/puzzles/puzzle-1.scr"));
    CHECK(!parse("puzzle1.scr"));
    CHECK(!parse(""));
}

void testOpenRejectsDocumentsWithoutPuzzleIds()
{
    TEST("openRejectsDocumentsWithoutPuzzleIds");
    const TemporaryDirectory directory;
    SplatPainter painter;

    CHECK(!painter.open(requestFor(directory, "scratch.scr"), testManifest()));
    CHECK(!painter.active());
    CHECK(!painter.status().empty());

    // A puzzle with no board is equally unpaintable.
    CHECK(!painter.open(
        requestFor(directory, "puzzles/puzzle7.scr", 0, 0), testManifest()));
    CHECK(!painter.active());
}

void testOpenReportsAMissingManifestEntry()
{
    TEST("openReportsAMissingManifestEntry");
    const TemporaryDirectory directory;
    SplatPainter painter;

    // The fixture only declares a splat map for puzzle 7.
    CHECK(!painter.open(
        requestFor(directory, "puzzles/puzzle0.scr"), testManifest()));
    CHECK(!painter.active());
    CHECK(painter.status().find("GroundSplatMapPuzzle0") != std::string::npos);
}

void testOpenCreatesABlankMapWhenTheFileIsMissing()
{
    TEST("openCreatesABlankMapWhenTheFileIsMissing");
    const TemporaryDirectory directory;
    SplatPainter painter;

    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(painter.active());
    CHECK(painter.location().has_value());
    CHECK(painter.location() == PuzzleId { 7 });
    CHECK(!painter.dirty());
    CHECK(painter.canvas().width() == 13 * SplatCanvas::texelsPerTile);
    CHECK(painter.canvas().height() == 7 * SplatCanvas::texelsPerTile);
    CHECK(painter.canvas().weightAt(0, 0) == 0);
}

void testOpenUsesStableOverworldTextureIdentity()
{
    TEST("openUsesStableOverworldTextureIdentity");
    const TemporaryDirectory directory;
    SplatPainter painter;
    SplatPainter::OpenRequest request =
        requestFor(directory, "overworld/screen7.scr", 9, 7);
    request.textureName = "GroundSplatMapOverworld7";

    CHECK(painter.open(request, testManifest()));
    CHECK(painter.active());
    CHECK(!painter.location().has_value());
    CHECK(painter.documentPath() == request.documentPath);
    CHECK(painter.canvas().width() == 9 * SplatCanvas::texelsPerTile);
    painter.brush() = solidWhite;
    CHECK(painter.beginStroke({ 4.0f, 3.0f }));
    painter.endStroke();
    CHECK(painter.save());
    CHECK(std::filesystem::exists(
        directory.path() / "assets/custom/textures/ground_splat_overworld_7.png"));
}

void testOpenLoadsAnExistingMap()
{
    TEST("openLoadsAnExistingMap");
    const TemporaryDirectory directory;
    const std::filesystem::path file = directory.path() / "assets" /
        "custom" / "textures" / "GroundSplatMapPuzzle7.png";
    std::filesystem::create_directories(file.parent_path());

    const uint32_t width = 13 * SplatCanvas::texelsPerTile;
    const uint32_t height = 7 * SplatCanvas::texelsPerTile;
    writeGrayscalePng(file, width, height,
        std::vector<uint8_t>(
            static_cast<std::size_t>(width) * height, 77));

    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(painter.canvas().weightAt(5, 5) == 77);
    CHECK(!painter.dirty());
}

void testStrokesPaintAndMarkDirty()
{
    TEST("strokesPaintAndMarkDirty");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;

    const uint64_t before = painter.revision();
    CHECK(painter.beginStroke({ 6.0f, 3.0f }));
    CHECK(painter.strokeInProgress());
    CHECK(painter.dirty());
    CHECK(painter.revision() > before);
    CHECK(painter.canvas().weightAt(
        6 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile) == 255);

    // Dragging fills the gap between samples.
    CHECK(painter.paintTo({ 9.0f, 3.0f }));
    CHECK(painter.canvas().weightAt(
        8 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile) == 255);

    painter.endStroke();
    CHECK(!painter.strokeInProgress());
    CHECK(painter.undoDepth() == 1);
}

void testUndoRevertsWholeStrokesNotSamples()
{
    TEST("undoRevertsWholeStrokesNotSamples");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;

    // One stroke made of many samples must undo as one step - that is the
    // whole point of tying undo to press/release rather than to stamps.
    painter.beginStroke({ 2.0f, 3.0f });
    painter.paintTo({ 4.0f, 3.0f });
    painter.paintTo({ 6.0f, 3.0f });
    painter.paintTo({ 8.0f, 3.0f });
    painter.endStroke();
    CHECK(painter.undoDepth() == 1);

    painter.beginStroke({ 2.0f, 5.0f });
    painter.endStroke();
    CHECK(painter.undoDepth() == 2);

    // Undo the second stroke: the first survives.
    CHECK(painter.undo());
    CHECK(painter.canvas().weightAt(
        2 * SplatCanvas::texelsPerTile, 5 * SplatCanvas::texelsPerTile) == 0);
    CHECK(painter.canvas().weightAt(
        6 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile) == 255);

    // Undo the first: back to blank.
    CHECK(painter.undo());
    CHECK(painter.canvas().weightAt(
        6 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile) == 0);
    CHECK(painter.undoDepth() == 0);
    CHECK(!painter.undo());
}

void testNoOpStrokesLeaveNoUndoStep()
{
    TEST("noOpStrokesLeaveNoUndoStep");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;

    // Painting well off the board changes nothing. Recording an undo step for
    // it would make Ctrl+Z appear broken.
    painter.beginStroke({ -80.0f, -80.0f });
    painter.paintTo({ -70.0f, -70.0f });
    painter.endStroke();
    CHECK(painter.undoDepth() == 0);
    CHECK(!painter.dirty());

    // A stroke that does land records exactly one step.
    painter.beginStroke({ 6.0f, 3.0f });
    painter.endStroke();
    CHECK(painter.undoDepth() == 1);

    // Repeating it leaves the fully covered interior alone - that part is
    // already saturated. The anti-aliased rim keeps creeping toward the target
    // across strokes, which is ordinary paint build-up rather than a bug, so
    // this is deliberately not asserted to be a whole-stamp no-op.
    const std::vector<uint8_t> before = painter.canvas().snapshot();
    painter.beginStroke({ 6.0f, 3.0f });
    painter.endStroke();
    const uint32_t centre = 6 * SplatCanvas::texelsPerTile;
    const uint32_t row = 3 * SplatCanvas::texelsPerTile;
    CHECK(painter.canvas().weightAt(centre, row) == 255);
    CHECK(before[static_cast<std::size_t>(row) * painter.canvas().width() +
              centre] == 255);
    // Ground well outside the brush is untouched by either stroke.
    CHECK(painter.canvas().weightAt(0, 0) == 0);
}

void testUndoHistoryIsCapped()
{
    TEST("undoHistoryIsCapped");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;
    painter.brush().radiusTiles = 0.2f;

    // Each entry is a full canvas copy, so history must not grow without
    // bound over a long editing session.
    for (int i = 0; i < static_cast<int>(SplatPainter::maxUndoSteps) + 10; ++i) {
        painter.beginStroke(
            { 1.0f + static_cast<float>(i) * 0.25f, 3.0f });
        painter.endStroke();
    }
    CHECK(painter.undoDepth() == SplatPainter::maxUndoSteps);
}

void testInterruptedStrokeStillRecordsUndo()
{
    TEST("interruptedStrokeStillRecordsUndo");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;

    // A second press without a release (focus lost mid-drag) must close the
    // first stroke rather than discard its undo entry.
    painter.beginStroke({ 3.0f, 3.0f });
    painter.beginStroke({ 8.0f, 5.0f });
    CHECK(painter.undoDepth() == 1);
    painter.endStroke();
    CHECK(painter.undoDepth() == 2);
}

void testPaintingRequiresAnOpenSessionAndAStroke()
{
    TEST("paintingRequiresAnOpenSessionAndAStroke");
    SplatPainter painter;
    CHECK(!painter.beginStroke({ 1.0f, 1.0f }));
    CHECK(!painter.paintTo({ 1.0f, 1.0f }));
    CHECK(!painter.undo());
    CHECK(!painter.save());
    painter.endStroke(); // must not crash

    const TemporaryDirectory directory;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    // Dragging without having pressed paints nothing.
    CHECK(!painter.paintTo({ 6.0f, 3.0f }));
    CHECK(!painter.dirty());
}

void testSaveWritesBothTrees()
{
    TEST("saveWritesBothTrees");
    const TemporaryDirectory directory;
    const std::filesystem::path runtimeRoot = directory.path() / "staged";
    std::filesystem::create_directories(runtimeRoot);
    std::ofstream(runtimeRoot / "manifest.json", std::ios::binary) << "{}";
    std::ofstream(runtimeRoot / "content.index", std::ios::binary)
        << "format 1\ngame-version editor-test\n";
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;
    painter.beginStroke({ 6.0f, 3.0f });
    painter.endStroke();
    CHECK(painter.dirty());

    CHECK(painter.save());
    CHECK(!painter.dirty());

    const std::filesystem::path relative =
        std::filesystem::path("custom") / "textures" /
        "GroundSplatMapPuzzle7.png";
    const std::filesystem::path source =
        directory.path() / "assets" / relative;
    const std::filesystem::path staged =
        directory.path() / "staged" / relative;
    CHECK(std::filesystem::exists(source));
    // The staged copy is what the running game reads, so a painted map has to
    // survive a restart without re-running the content pipeline.
    CHECK(std::filesystem::exists(staged));
    validateContentPackage(runtimeRoot, "editor-test");

    // Reopening reads back exactly what was painted.
    SplatPainter reopened;
    CHECK(reopened.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(reopened.canvas().weights() == painter.canvas().weights());
}

void testSaveInvalidatesPreparedPixelsAndRemainsRetryable()
{
    TEST("saveInvalidatesPreparedPixelsAndRemainsRetryable");
    const TemporaryDirectory directory;
    const std::filesystem::path runtimeRoot = directory.path() / "staged";
    std::filesystem::create_directories(runtimeRoot);
    std::ofstream(runtimeRoot / "manifest.json", std::ios::binary) << "{}";
    std::ofstream(runtimeRoot / "content.index", std::ios::binary)
        << "format 1\ngame-version editor-test\n";

    const std::filesystem::path relative =
        "custom/textures/GroundSplatMapPuzzle7.png";
    const uint32_t width = 13 * SplatCanvas::texelsPerTile;
    const uint32_t height = 7 * SplatCanvas::texelsPerTile;
    const std::vector<uint8_t> black(
        static_cast<std::size_t>(width) * height, 0);
    std::filesystem::create_directories(
        (directory.path() / "assets" / relative).parent_path());
    std::filesystem::create_directories(
        (runtimeRoot / relative).parent_path());
    writeGrayscalePng(directory.path() / "assets" / relative,
        width, height, black);
    writeGrayscalePng(runtimeRoot / relative, width, height, black);

    const AssetManifest::Texture& texture = testManifest().textures().at(3);
    const TextureSourceIdentity identity =
        manifestTextureSourceIdentity(texture, texture.path);
    TextureSourceIdentity alternate = identity;
    alternate.interpretation.wrapU = TextureAddressMode::Repeat;
    ImageData initial { .width = 4, .height = 4 };
    initial.rgba.resize(4U * 4U * 4U, std::byte { 0 });
    for (std::size_t alpha = 3; alpha < initial.rgba.size(); alpha += 4) {
        initial.rgba[alpha] = std::byte { 255 };
    }
    const std::filesystem::path artifact =
        runtimeRoot / compressedTextureArtifactPath(identity);
    const std::filesystem::path alternateArtifact =
        runtimeRoot / compressedTextureArtifactPath(alternate);
    writeBytes(artifact, buildBc7Ktx2(initial, identity.interpretation));
    writeBytes(alternateArtifact,
        buildBc7Ktx2(initial, alternate.interpretation));

    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;
    painter.beginStroke({ 6.0f, 3.0f });
    painter.endStroke();
    CHECK(painter.save());
    CHECK(!std::filesystem::exists(artifact));
    CHECK(!std::filesystem::exists(alternateArtifact));

    const PreparedTextureSource bc7Load =
        loadPreparedTextureSource(runtimeRoot, identity, true);
    const PreparedTextureSource rawLoad =
        loadPreparedTextureSource(runtimeRoot, identity, false);
    CHECK(std::holds_alternative<ImageData>(bc7Load));
    CHECK(std::holds_alternative<ImageData>(rawLoad));
    const ImageData& published = std::get<ImageData>(bc7Load);
    const std::size_t centre =
        (static_cast<std::size_t>(3 * SplatCanvas::texelsPerTile) * width +
            6 * SplatCanvas::texelsPerTile) * 4U;
    CHECK(published.rgba.at(centre + 1) == static_cast<std::byte>(255));

    painter.beginStroke({ 3.0f, 3.0f });
    painter.endStroke();
    std::filesystem::create_directories(artifact);
    std::ofstream(artifact / "obstruction", std::ios::binary) << "x";
    CHECK(!painter.save());
    CHECK(painter.dirty());
    std::filesystem::remove_all(artifact);
    CHECK(painter.save());
    CHECK(!painter.dirty());
    validateContentPackage(runtimeRoot, "editor-test");
}

void testOpenResizesAMapThatNoLongerMatchesTheBoard()
{
    TEST("openResizesAMapThatNoLongerMatchesTheBoard");
    const TemporaryDirectory directory;
    const std::filesystem::path file = directory.path() / "assets" /
        "custom" / "textures" / "GroundSplatMapPuzzle7.png";
    std::filesystem::create_directories(file.parent_path());

    // A map sized for a 4x4 board, opened against a 13x7 one - exactly what a
    // board resize in the editor leaves behind. The shader derives coverage
    // from the texture's dimensions, so leaving it alone means the map covers
    // only the first 4x4 tiles and the rest repeats the clamped edge.
    const uint32_t width = 4 * SplatCanvas::texelsPerTile;
    const uint32_t height = 4 * SplatCanvas::texelsPerTile;
    writeGrayscalePng(file, width, height,
        std::vector<uint8_t>(static_cast<std::size_t>(width) * height, 200));

    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(painter.active());
    CHECK(painter.canvas().width() == 13 * SplatCanvas::texelsPerTile);
    CHECK(painter.canvas().height() == 7 * SplatCanvas::texelsPerTile);
    // Existing paint survives where the boards overlap...
    CHECK(painter.canvas().weightAt(0, 0) == 200);
    // ...and the newly exposed area is base material, not smeared edge.
    CHECK(painter.canvas().weightAt(
        12 * SplatCanvas::texelsPerTile, 6 * SplatCanvas::texelsPerTile) == 0);
    // Dirty, because the on-disk map still has the old size.
    CHECK(painter.dirty());
    CHECK(painter.status().find("4x4") != std::string::npos);
    CHECK(painter.status().find("13x7") != std::string::npos);

    // Saving writes the resized map, so reopening is a clean no-op.
    CHECK(painter.save());
    SplatPainter reopened;
    CHECK(reopened.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(!reopened.dirty());
    CHECK(reopened.canvas().width() == 13 * SplatCanvas::texelsPerTile);
}

void testFollowBoardResizeDuringASession()
{
    TEST("followBoardResizeDuringASession");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;
    painter.beginStroke({ 2.0f, 2.0f });
    painter.endStroke();
    CHECK(painter.undoDepth() == 1);
    const uint64_t before = painter.revision();

    // Resizing the board while painting must take the map with it.
    CHECK(painter.followBoardResize(20, 12));
    CHECK(painter.canvas().width() == 20 * SplatCanvas::texelsPerTile);
    CHECK(painter.canvas().height() == 12 * SplatCanvas::texelsPerTile);
    CHECK(painter.revision() > before);
    CHECK(painter.dirty());
    // Paint inside the old extent survives.
    CHECK(painter.canvas().weightAt(
        2 * SplatCanvas::texelsPerTile, 2 * SplatCanvas::texelsPerTile) == 255);
    // Undo history was sized for the old canvas, so it is dropped rather than
    // left to fail silently on restore.
    CHECK(painter.undoDepth() == 0);
    CHECK(!painter.undo());

    // Painting the newly exposed area works.
    CHECK(painter.beginStroke({ 18.0f, 10.0f }));
    painter.endStroke();
    CHECK(painter.canvas().weightAt(
        18 * SplatCanvas::texelsPerTile,
        10 * SplatCanvas::texelsPerTile) == 255);

    // No-ops: same size, degenerate size, and no open session.
    CHECK(!painter.followBoardResize(20, 12));
    CHECK(!painter.followBoardResize(0, 5));
    SplatPainter closed;
    CHECK(!closed.followBoardResize(4, 4));
}

void testCreateBlankSplatMapWritesBothTrees()
{
    TEST("createBlankSplatMapWritesBothTrees");
    const TemporaryDirectory directory;
    const std::filesystem::path source = directory.path() / "assets";
    const std::filesystem::path staged = directory.path() / "staged";

    const CreatedSplatMap created = createBlankSplatMap(
        { 24 }, 10, 6, source, staged);
    CHECK(created.created);
    CHECK(created.relativePath ==
        "custom/textures/GroundSplatMapPuzzle24.png");
    CHECK(std::filesystem::exists(source / created.relativePath));
    // The staged copy is what the running game reads, so a map created in the
    // editor has to appear there too or it would not load until the content
    // pipeline reran.
    CHECK(std::filesystem::exists(staged / created.relativePath));

    // Board-sized at the shared density, and blank (all base material), which
    // is the predictable starting point for painting.
    const ImageData image = loadRgbaImage(source / created.relativePath);
    CHECK(image.width == 10 * SplatCanvas::texelsPerTile);
    CHECK(image.height == 6 * SplatCanvas::texelsPerTile);
    CHECK(image.rgba[0] == static_cast<std::byte>(255));
    CHECK(image.rgba[1] == static_cast<std::byte>(0));
    CHECK(image.rgba[2] == static_cast<std::byte>(0));
    CHECK(image.rgba[3] == static_cast<std::byte>(0));
}

void testCreateBlankSplatMapNeverOverwrites()
{
    TEST("createBlankSplatMapNeverOverwrites");
    const TemporaryDirectory directory;
    const std::filesystem::path source = directory.path() / "assets";
    const std::filesystem::path relative =
        "custom/textures/GroundSplatMapPuzzle24.png";
    std::filesystem::create_directories((source / relative).parent_path());

    // Stand in for a painted map: distinctive content at a different size.
    const uint32_t width = 4 * SplatCanvas::texelsPerTile;
    const uint32_t height = 4 * SplatCanvas::texelsPerTile;
    writeGrayscalePng(source / relative, width, height,
        std::vector<uint8_t>(static_cast<std::size_t>(width) * height, 199));

    // Pressing the button on a puzzle that already has a map must report
    // success - the caller only needs the entry to exist - without touching a
    // single byte of what is there.
    const CreatedSplatMap created = createBlankSplatMap(
        { 24 }, 10, 6, source, {});
    CHECK(created.created);
    CHECK(created.relativePath == relative);
    const ImageData image = loadRgbaImage(source / relative);
    CHECK(image.width == width);
    CHECK(image.height == height);
    CHECK(image.rgba[0] == static_cast<std::byte>(199));
}

void testCreateBlankSplatMapRejectsAnEmptyBoard()
{
    TEST("createBlankSplatMapRejectsAnEmptyBoard");
    const TemporaryDirectory directory;
    const CreatedSplatMap created = createBlankSplatMap(
        { 0 }, 0, 0, directory.path() / "assets", {});
    CHECK(!created.created);
    CHECK(!created.message.empty());
    CHECK(!std::filesystem::exists(
        directory.path() / "assets" / created.relativePath));
}

void testCreatedMapIsImmediatelyPaintable()
{
    TEST("createdMapIsImmediatelyPaintable");
    // End to end: create the map, then open it exactly as the button does
    // once the manifest entry exists. This is the workflow that previously
    // required running the Python generator and restarting.
    const TemporaryDirectory directory;
    const CreatedSplatMap created = createBlankSplatMap(
        { 7 },
        13,
        7,
        directory.path() / "assets",
        directory.path() / "staged");
    CHECK(created.created);

    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(painter.active());
    CHECK(!painter.dirty());
    CHECK(painter.canvas().width() == 13 * SplatCanvas::texelsPerTile);
    painter.brush() = solidWhite;
    CHECK(painter.beginStroke({ 6.0f, 3.0f }));
    painter.endStroke();
    CHECK(painter.save());
}

void testUniqueBlankMapSkipsRegisteredAndUnregisteredMasks()
{
    TEST("uniqueBlankMapSkipsRegisteredAndUnregisteredMasks");
    const TemporaryDirectory directory;
    const std::filesystem::path source = directory.path() / "assets";
    const std::filesystem::path staged = directory.path() / "staged";
    AssetManifest manifest = testManifest();
    (void)manifest.addTexture({
        .name = "GroundSplatMapPuzzle7_BlendMask_1",
        .path = "custom/textures/registered_elsewhere.png",
    });
    (void)manifest.addTexture({
        .name = "RegisteredUnderAnotherName",
        .path = "custom/textures/nested/../GroundSplatMapPuzzle7_BlendMask_2.png",
    });
    (void)manifest.addTexture({
        .name = "RegisteredWithOtherSeparators",
        .path = "custom\\textures\\.\\GroundSplatMapPuzzle7_BlendMask_3.png",
    });

    const std::filesystem::path sourcePaint = source / "custom/textures/"
        "GroundSplatMapPuzzle7_BlendMask_4.png";
    const std::filesystem::path runtimePaint = staged / "custom/textures/"
        "GroundSplatMapPuzzle7_BlendMask_5.png";
    std::filesystem::create_directories(sourcePaint.parent_path());
    std::filesystem::create_directories(runtimePaint.parent_path());
    writeGrayscalePng(sourcePaint, 8, 4, std::vector<uint8_t>(32, 199));
    writeGrayscalePng(runtimePaint, 6, 3, std::vector<uint8_t>(18, 103));
    const std::vector<char> originalSource = readBytes(sourcePaint);
    const std::vector<char> originalRuntime = readBytes(runtimePaint);

    const CreatedSplatMap first = createUniqueBlankSplatMap(
        "GroundSplatMapPuzzle7", 10, 6, source, staged, manifest);
    CHECK(first.created);
    CHECK(first.textureName == "GroundSplatMapPuzzle7_BlendMask_6");
    CHECK(first.relativePath ==
        "custom/textures/GroundSplatMapPuzzle7_BlendMask_6.png");
    const std::optional<SplatCanvas> canvas = SplatCanvas::fromImage(
        loadRgbaImage(source / first.relativePath));
    CHECK(canvas.has_value());
    CHECK(canvas && canvas->width() == 10 * SplatCanvas::texelsPerTile);
    CHECK(canvas && canvas->height() == 6 * SplatCanvas::texelsPerTile);
    CHECK(canvas && canvas->weights() == SplatCanvas::createForBoard(10, 6).weights());
    const std::vector<char> firstBytes = readBytes(source / first.relativePath);
    CHECK(!firstBytes.empty());
    CHECK(readBytes(staged / first.relativePath) == firstBytes);

    // Repeated clicks must allocate a fresh path even before the caller has
    // added the first result to the in-memory or on-disk manifest.
    const CreatedSplatMap second = createUniqueBlankSplatMap(
        "GroundSplatMapPuzzle7", 4, 3, source, staged, manifest);
    CHECK(second.created);
    CHECK(second.textureName == "GroundSplatMapPuzzle7_BlendMask_7");
    CHECK(second.relativePath != first.relativePath);
    CHECK(readBytes(source / first.relativePath) == firstBytes);
    CHECK(readBytes(staged / first.relativePath) == firstBytes);
    CHECK(readBytes(sourcePaint) == originalSource);
    CHECK(readBytes(runtimePaint) == originalRuntime);
    CHECK(!std::filesystem::exists(staged / "custom/textures/"
        "GroundSplatMapPuzzle7_BlendMask_4.png"));
    CHECK(!std::filesystem::exists(source / "custom/textures/"
        "GroundSplatMapPuzzle7_BlendMask_5.png"));
}

void testUniqueBlankMapCanReplaceAnExplicitMaskWithoutLosingPaint()
{
    TEST("uniqueBlankMapCanReplaceAnExplicitMaskWithoutLosingPaint");
    const TemporaryDirectory directory;
    const SplatPainter::OpenRequest oldRequest =
        requestFor(directory, "puzzles/puzzle7.scr");
    AssetManifest manifest = testManifest();
    SplatPainter originalPainter;
    CHECK(originalPainter.open(oldRequest, manifest));
    originalPainter.brush() = solidWhite;
    CHECK(originalPainter.beginStroke({ 6.0f, 3.0f }));
    originalPainter.endStroke();
    CHECK(originalPainter.save());
    const std::filesystem::path oldSource = oldRequest.sourceAssetRoot /
        "custom/textures/GroundSplatMapPuzzle7.png";
    const std::filesystem::path oldRuntime = oldRequest.runtimeAssetRoot /
        "custom/textures/GroundSplatMapPuzzle7.png";
    const std::vector<char> paintedBytes = readBytes(oldSource);

    const CreatedSplatMap created = createUniqueBlankSplatMap(
        "GroundSplatMapPuzzle7", 13, 7,
        oldRequest.sourceAssetRoot, oldRequest.runtimeAssetRoot, manifest);
    CHECK(created.created);
    (void)manifest.addTexture({
        .name = created.textureName,
        .path = created.relativePath,
        .tiling = false,
        .filter = TextureFilter::Linear,
        .colorSpace = TextureColorSpace::Linear,
    });

    // An explicit selected map also works in an unsaved document; its mask
    // identity does not have to be derived from a puzzle's filename.
    SplatPainter::OpenRequest newRequest = oldRequest;
    newRequest.documentPath = directory.path() / "draft.scr";
    newRequest.textureName = created.textureName;
    SplatPainter freshPainter;
    CHECK(freshPainter.open(newRequest, manifest));
    CHECK(freshPainter.active());
    CHECK(!freshPainter.dirty());
    CHECK(freshPainter.canvas().weightAt(
        6 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile) == 0);
    freshPainter.brush() = solidWhite;
    CHECK(freshPainter.beginStroke({ 2.0f, 2.0f }));
    freshPainter.endStroke();
    CHECK(freshPainter.save());
    CHECK(readBytes(oldSource) == paintedBytes);
    CHECK(readBytes(oldRuntime) == paintedBytes);
    CHECK(readBytes(newRequest.sourceAssetRoot / created.relativePath) ==
        readBytes(newRequest.runtimeAssetRoot / created.relativePath));
}

void testUniqueBlankMapKeepsUnrestrictedNamesInsideTextures()
{
    TEST("uniqueBlankMapKeepsUnrestrictedNamesInsideTextures");
    const TemporaryDirectory directory;
    const std::filesystem::path source = directory.path() / "assets";
    const CreatedSplatMap created = createUniqueBlankSplatMap(
        "../../custom\\mask: name", 2, 2, source, {}, testManifest());
    CHECK(created.created);
    CHECK(created.textureName.find_first_of("./\\: ") == std::string::npos);
    CHECK(std::filesystem::path(created.relativePath).parent_path() ==
        std::filesystem::path("custom/textures"));
    CHECK((source / created.relativePath).lexically_relative(source).parent_path()
        == std::filesystem::path("custom/textures"));
    CHECK(std::filesystem::exists(source / created.relativePath));
}

void testUniqueBlankMapRejectsInvalidRequestsBeforeWriting()
{
    TEST("uniqueBlankMapRejectsInvalidRequestsBeforeWriting");
    const TemporaryDirectory directory;
    const std::filesystem::path source = directory.path() / "assets";
    const std::filesystem::path staged = directory.path() / "staged";
    const CreatedSplatMap emptyBoard = createUniqueBlankSplatMap(
        "GroundSplatMapPuzzle7", 0, 7, source, staged, testManifest());
    CHECK(!emptyBoard.created);
    CHECK(!emptyBoard.message.empty());
    const CreatedSplatMap emptyName = createUniqueBlankSplatMap(
        "", 13, 7, source, staged, testManifest());
    CHECK(!emptyName.created);
    CHECK(!emptyName.message.empty());

    // Some filesystems treat an oversized filename as absent rather than an
    // inspection error. Reject it consistently before creating either tree.
    const CreatedSplatMap oversizedName = createUniqueBlankSplatMap(
        std::string(300, 'x'), 13, 7, source, staged, testManifest());
    CHECK(!oversizedName.created);
    CHECK(oversizedName.message.find("too long") != std::string::npos);
    CHECK(!std::filesystem::exists(source));
    CHECK(!std::filesystem::exists(staged));
}

void testCloseResetsEverything()
{
    TEST("closeResetsEverything");
    const TemporaryDirectory directory;
    SplatPainter painter;
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    painter.brush() = solidWhite;
    painter.beginStroke({ 6.0f, 3.0f });
    painter.endStroke();

    painter.close();
    CHECK(!painter.active());
    CHECK(!painter.dirty());
    CHECK(!painter.location().has_value());
    CHECK(painter.undoDepth() == 0);
    CHECK(painter.texture().isNone());
    // Re-opening after a close starts clean rather than resuming the old
    // canvas, which would leak one puzzle's paint onto another.
    CHECK(painter.open(
        requestFor(directory, "puzzles/puzzle7.scr"), testManifest()));
    CHECK(painter.canvas().weightAt(
        6 * SplatCanvas::texelsPerTile, 3 * SplatCanvas::texelsPerTile) == 0);
}

void testBlueAndAlphaWeightsSurviveTiledSaveReopenAndUndo()
{
    TEST("blueAndAlphaWeightsSurviveTiledSaveReopenAndUndo");
    const TemporaryDirectory directory;
    const AssetManifest manifest = tiledManifest();
    const auto request = tiledRequest(directory);
    SplatPainter painter;
    CHECK(painter.open(request, manifest));
    const auto blank = painter.canvas().snapshot();
    painter.brush() = solidWhite;
    painter.brush().color = SplatCanvas::BrushColor::Layer2;
    CHECK(painter.beginStroke({ 4, 1.5f }));
    painter.endStroke();
    const uint32_t y = 3 * SplatCanvas::texelsPerTile / 2;
    CHECK(painter.canvas().weightAt(painter.canvas().width() - 1, y, 2) == 255);
    CHECK(painter.mapCanvas(1).weightAt(0, y, 2) == 255);
    const auto blue = painter.canvas().snapshot();
    painter.brush().color = SplatCanvas::BrushColor::Layer3;
    painter.brush().opacity = 0.5f;
    CHECK(painter.beginStroke({ 4, 1.5f }));
    painter.endStroke();
    CHECK(painter.canvas().weightAt(painter.canvas().width() - 1, y, 3) == 128);
    CHECK(painter.mapCanvas(1).weightAt(0, y, 3) == 128);
    CHECK(painter.save());

    SplatPainter reopened;
    CHECK(reopened.open(request, manifest));
    for (std::size_t index = 0; index < painter.mapCount(); ++index) {
        CHECK(reopened.mapCanvas(index).snapshot() == painter.mapCanvas(index).snapshot());
    }
    CHECK(painter.undo());
    CHECK(painter.canvas().snapshot() == blue);
    CHECK(painter.mapCanvas(1).weightAt(0, y, 3) == 0);
    CHECK(painter.undo());
    CHECK(painter.canvas().snapshot() == blank);
    CHECK(painter.mapCanvas(1).weightAt(0, y, 0) == 255);
}

} // namespace

int main()
{
    testTiledSpilloverMatchesAContinuousCanvas();
    testTiledStrokesKeepOpacityAndUndoTogether();
    testTiledSaveWritesChangedMapsAndRetriesPublication();
    testTiledOpenRejectsAmbiguousTargets();
    testTiledNoOpsAndResizeClearAllHistory();
    testPuzzlePathParsing();
    testOpenRejectsDocumentsWithoutPuzzleIds();
    testOpenReportsAMissingManifestEntry();
    testOpenCreatesABlankMapWhenTheFileIsMissing();
    testOpenUsesStableOverworldTextureIdentity();
    testOpenLoadsAnExistingMap();
    testStrokesPaintAndMarkDirty();
    testUndoRevertsWholeStrokesNotSamples();
    testNoOpStrokesLeaveNoUndoStep();
    testUndoHistoryIsCapped();
    testInterruptedStrokeStillRecordsUndo();
    testPaintingRequiresAnOpenSessionAndAStroke();
    testSaveWritesBothTrees();
    testSaveInvalidatesPreparedPixelsAndRemainsRetryable();
    testOpenResizesAMapThatNoLongerMatchesTheBoard();
    testFollowBoardResizeDuringASession();
    testCreateBlankSplatMapWritesBothTrees();
    testCreateBlankSplatMapNeverOverwrites();
    testCreateBlankSplatMapRejectsAnEmptyBoard();
    testCreatedMapIsImmediatelyPaintable();
    testUniqueBlankMapSkipsRegisteredAndUnregisteredMasks();
    testUniqueBlankMapCanReplaceAnExplicitMaskWithoutLosingPaint();
    testUniqueBlankMapKeepsUnrestrictedNamesInsideTextures();
    testUniqueBlankMapRejectsInvalidRequestsBeforeWriting();
    testCloseResetsEverything();
    testBlueAndAlphaWeightsSurviveTiledSaveReopenAndUndo();

    if (failures == 0) {
        std::cout << "SplatPainterTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "SplatPainterTests: "
              << failures << " of " << checks << " checks failed\n";
    return 1;
}
