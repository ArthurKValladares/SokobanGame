// The bake that decides where a Floating level's background islands stand:
// that the map of what the level covers of its picture is right, that every
// island the bake keeps shows past the terrain and overlaps no other in the
// picture, that a level and a seed always give the same islands, that a
// Grounded level gets none, and that baking a campaign's puzzles where they
// lie changes each file once.
//
// With the shipped campaign at hand it also holds every shipped puzzle to
// the bake it was saved with: a Floating puzzle carries islands, none of
// them has ended up behind the board, and no two of them overlap.

#include "TestAssetRoot.hpp"
#include "TestHarness.hpp"
#include "ScopedTestDirectory.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/Puzzle.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/Rules.hpp"
#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace sokoban;

// A board of plain ground with the hero on it.
Puzzle::Definition board(std::size_t width, std::size_t height)
{
    std::vector<std::string> ground(height, std::string(width, '.'));
    std::vector<std::string> above(height, std::string(width, ' '));
    above[height / 2][width / 2] = 'C';
    return { .layers = { ground, above } };
}

// The frame a level opens on, built the way the bake builds it.
RenderFrameData openingFrame(const Puzzle::Definition& definition, const AssetManifest& manifest)
{
    const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "bake test");
    const GameState state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    PresentationSettings settings;
    settings.applyTileScales(manifest);
    settings.geometry.processGroundGeometry = false;
    return RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzle, .state = state, .projectedState = state,
        .presentation = presentation, .settings = settings,
    });
}

std::string textOf(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    std::stringstream text;
    text << input.rdbuf();
    return text.str();
}

void testTheCoverMapMarksWhatAnOutlineCovers()
{
    TEST("theCoverMapMarksWhatAnOutlineCovers");
    TerrainCoverMap map(64, 36);
    CHECK(map.coveredShare() == 0.0f);
    CHECK(!map.covered({ 0.0f, 0.0f }));
    // Outside the picture nothing shows, which is the same as covered.
    CHECK(map.covered({ 1.5f, 0.0f }) && map.covered({ 0.0f, -1.2f }));

    // The picture's left half.
    const std::array left { Vec2 { -1.0f, -1.0f }, Vec2 { 0.0f, -1.0f }, Vec2 { 0.0f, 1.0f },
        Vec2 { -1.0f, 1.0f } };
    map.cover(left);
    CHECK(map.covered({ -0.5f, 0.0f }) && map.covered({ -0.9f, -0.9f }));
    CHECK(!map.covered({ 0.5f, 0.0f }) && !map.covered({ 0.9f, 0.9f }));
    CHECK(std::abs(map.coveredShare() - 0.5f) < 0.05f);

    // Points in any order cover their outline, and no more than it.
    TerrainCoverMap diamond(64, 64);
    const std::array points { Vec2 { 0.0f, 0.5f }, Vec2 { 0.0f, -0.5f }, Vec2 { 0.5f, 0.0f },
        Vec2 { -0.5f, 0.0f }, Vec2 { 0.0f, 0.0f } };
    diamond.cover(points);
    CHECK(diamond.covered({ 0.0f, 0.0f }) && diamond.covered({ 0.2f, 0.2f }));
    CHECK(!diamond.covered({ 0.45f, 0.45f }) && !diamond.covered({ -0.45f, 0.45f }));
    CHECK(std::abs(diamond.coveredShare() - 0.125f) < 0.03f);

    // An outline that leaves the picture covers the part inside it.
    TerrainCoverMap wide(32, 32);
    const std::array beyond { Vec2 { -3.0f, -0.5f }, Vec2 { 3.0f, -0.5f }, Vec2 { 3.0f, 0.5f },
        Vec2 { -3.0f, 0.5f } };
    wide.cover(beyond);
    CHECK(wide.covered({ -0.95f, 0.0f }) && wide.covered({ 0.95f, 0.0f }));
    CHECK(!wide.covered({ 0.0f, 0.8f }));
    // Too few points to enclose anything, and a map of no size, are no map.
    const std::array line { Vec2 { -0.5f, 0.9f }, Vec2 { 0.5f, 0.9f } };
    const float before = wide.coveredShare();
    wide.cover(line);
    CHECK(wide.coveredShare() >= before);
    const TerrainCoverMap none;
    CHECK(none.covered({ 0.0f, 0.0f }) && none.coveredShare() == 1.0f);
}

void testPictureBoxesKnowWhenTheyAreTooClose()
{
    TEST("pictureBoxesKnowWhenTheyAreTooClose");
    const BackgroundIslandPictureBox box { { -0.2f, -0.1f }, { 0.2f, 0.3f } };
    const BackgroundIslandPictureBox inside { { -0.1f, 0.0f }, { 0.1f, 0.1f } };
    const BackgroundIslandPictureBox beside { { 0.25f, -0.1f }, { 0.5f, 0.3f } };
    const BackgroundIslandPictureBox above { { -0.2f, 0.36f }, { 0.2f, 0.6f } };
    const BackgroundIslandPictureBox cornerwise { { 0.25f, 0.36f }, { 0.5f, 0.6f } };
    CHECK(box.within(box, 0.0f) && box.within(inside, 0.0f) && inside.within(box, 0.0f));
    // Clear of one another, until more room is asked for than there is.
    CHECK(!box.within(beside, 0.0f) && !beside.within(box, 0.04f));
    CHECK(box.within(beside, 0.06f) && beside.within(box, 0.06f));
    CHECK(!box.within(above, 0.05f) && box.within(above, 0.07f));
    // Apart along either way is apart.
    CHECK(!box.within(cornerwise, 0.055f) && box.within(cornerwise, 0.07f));
}

void testSeedsFromNamesAreSteadyAndNeverZero()
{
    TEST("seedsFromNamesAreSteadyAndNeverZero");
    CHECK(backgroundIslandSeedFromName("puzzle15") == backgroundIslandSeedFromName("puzzle15"));
    CHECK(backgroundIslandSeedFromName("puzzle15") != backgroundIslandSeedFromName("puzzle16"));
    for (const std::string_view name : { "", "a", "puzzle0", "A much longer name than a file has" }) {
        CHECK(backgroundIslandSeedFromName(name) != 0);
    }
}

void testEveryBakedIslandShowsPastTheBoard(const AssetManifest& manifest)
{
    TEST("everyBakedIslandShowsPastTheBoard");
    const BackgroundIslandBakeSettings settings;
    // A board that fills the picture's middle and leaves sky round it.
    const Puzzle::Definition definition = board(8, 5);
    const RenderFrameData frame = openingFrame(definition, manifest);
    const IsoRenderLayout layout = isoRenderLayout(frame, settings.pictureExtent);
    const TerrainCoverMap cover = terrainCoverMap(
        frame, layout, settings.pictureExtent, settings.mapWidth, settings.mapHeight);
    // The board is in the picture and does not fill it.
    CHECK(cover.coveredShare() > 0.1f && cover.coveredShare() < 0.9f);
    CHECK(cover.covered({ 0.0f, 0.0f }));
    CHECK(!cover.covered({ -0.97f, 0.95f }));

    std::size_t placed = 0;
    for (const uint32_t seed : { 1U, 2U, 77U, 4242U, 0xfeedf00dU }) {
        const auto islands = bakeBackgroundIslands(definition, manifest, seed);
        CHECK(islands.has_value());
        if (!islands) continue;
        CHECK(!islands->empty());
        CHECK(islands->size() <= settings.nearIslands + settings.farIslands);
        CHECK(islands->size() <= backgroundIslandBakeCapacity);
        placed += islands->size();
        std::set<uint32_t> keys;
        std::size_t nearer = 0, farther = 0;
        for (const BackgroundIsland& island : *islands) {
            keys.insert(island.key);
            (island.farCopy ? farther : nearer) += 1;
            CHECK(island.kind < backgroundIslandKindCount());
            const BackgroundIslandLayer& layer = backgroundIslandLayers[island.farCopy ? 1 : 0];
            CHECK(island.position.z <= layer.top && island.position.z >= layer.bottom);
            CHECK(island.scale >= layer.smallest && island.scale <= layer.largest);
            CHECK(island.yawDegrees >= 0.0f && island.yawDegrees < 360.0f);
            // The point of the bake.
            CHECK(backgroundIslandVisibleShare(island, cover, layout, settings.pictureExtent) >=
                  settings.minimumVisibleShare);
        }
        CHECK(keys.size() == islands->size());
        CHECK(nearer <= settings.nearIslands && farther <= settings.farIslands);
        // No island overlaps another in the picture, in its layer or out.
        for (std::size_t a = 0; a < islands->size(); ++a) {
            const auto first = backgroundIslandPictureBox((*islands)[a], layout, settings.pictureExtent);
            CHECK(first.has_value());
            for (std::size_t b = a + 1; first && b < islands->size(); ++b) {
                const auto second = backgroundIslandPictureBox((*islands)[b], layout, settings.pictureExtent);
                CHECK(second && !first->within(*second, settings.gap));
            }
        }
        // The same level and seed give the same islands.
        CHECK(bakeBackgroundIslands(definition, manifest, seed) == islands);
        CHECK(bakeBackgroundIslands(frame, seed) == *islands);
    }
    CHECK(placed >= 10);
    // A different seed tries different places.
    CHECK(bakeBackgroundIslands(definition, manifest, 1) != bakeBackgroundIslands(definition, manifest, 2));

    // With no gap asked for they may stand closer, and so more may fit; with
    // a picture's width asked for, one is all there is room for.
    BackgroundIslandBakeSettings close;
    close.gap = 0.0f;
    BackgroundIslandBakeSettings lonely;
    lonely.gap = 4.0f;
    std::size_t closer = 0, apart = 0;
    for (const uint32_t seed : { 1U, 2U, 77U, 4242U, 0xfeedf00dU }) {
        closer += bakeBackgroundIslands(frame, seed, close).size();
        apart += bakeBackgroundIslands(frame, seed).size();
        CHECK(bakeBackgroundIslands(frame, seed, lonely).size() == 1);
    }
    CHECK(closer >= apart);

    // An island straight under the middle of the board is hidden by it, and
    // one far to the side is in the open.
    const Vec3 middle {
        static_cast<float>(frame.boardWidth) * 0.5f, static_cast<float>(frame.boardHeight) * 0.5f, 0.0f };
    const BackgroundIslandView view = backgroundIslandView(layout, settings.pictureExtent);
    const Vec3 down = normalizeOr(middle - view.eye, Vec3 { 0.0f, 0.0f, -1.0f });
    BackgroundIsland hidden;
    hidden.scale = 0.85f;
    hidden.position = view.eye + down * ((-40.0f - view.eye.z) / down.z);
    CHECK(backgroundIslandVisibleShare(hidden, cover, layout, settings.pictureExtent) < 0.2f);
}

void testWhatALevelCannotShowGetsNoIslands(const AssetManifest& manifest)
{
    TEST("whatALevelCannotShowGetsNoIslands");
    // A Grounded level has no sky for an island to stand in.
    Puzzle::Definition grounded = board(8, 5);
    grounded.levelType = LevelType::Grounded;
    const auto none = bakeBackgroundIslands(grounded, manifest, 5);
    CHECK(none.has_value() && none->empty());
    grounded.backgroundIslands = { .seed = 5, .islands = std::vector<BackgroundIsland>(2) };
    CHECK(bakeBackgroundIslandsInto(grounded, manifest, 9));
    CHECK(!grounded.backgroundIslands.islands.has_value());
    const RenderFrameData flat = openingFrame(grounded, manifest);
    CHECK(flat.flatBackground && !flat.skyCloudsEnabled);
    CHECK(flat.backgroundColor == config::groundedBackgroundColor);
    CHECK(flat.backgroundIslandCount == 0);
    CHECK(!flat.lighting.backgroundIslands.enabled && !flat.lighting.islandMist.enabled);
    CHECK(bakeBackgroundIslands(flat, 5).empty());

    // A level that does not load cannot be baked.
    const Puzzle::Definition broken { .layers = { { ".." } } };
    CHECK(!bakeBackgroundIslands(broken, manifest, 5).has_value());
    Puzzle::Definition unbaked = broken;
    CHECK(!bakeBackgroundIslandsInto(unbaked, manifest, 9));
    CHECK(!unbaked.backgroundIslands.islands.has_value());

    // A picture the level fills has no room. Every island would be behind
    // the terrain, so none is kept.
    const RenderFrameData frame = openingFrame(board(8, 5), manifest);
    BackgroundIslandBakeSettings strict;
    strict.minimumVisibleShare = 1.01f;
    CHECK(bakeBackgroundIslands(frame, 5, strict).empty());
}

void testALevelKeepsItsSeedAndItsIslandsInItsFile(const AssetManifest& manifest)
{
    TEST("aLevelKeepsItsSeedAndItsIslandsInItsFile");
    Puzzle::Definition definition = board(7, 4);
    // Unbaked, it has no record and draws no islands.
    for (const std::string& line : Puzzle::serializeDefinition(definition)) {
        CHECK(!line.starts_with("@islands"));
    }
    const RenderFrameData unbaked = openingFrame(definition, manifest);
    CHECK(unbaked.backgroundIslandSource == RenderFrameData::BackgroundIslandSource::Baked);
    CHECK(unbaked.backgroundIslandCount == 0);

    CHECK(bakeBackgroundIslandsInto(definition, manifest, 31));
    CHECK(definition.backgroundIslands.seed == 31);
    CHECK(definition.backgroundIslands.islands.has_value());
    const auto first = definition.backgroundIslands.islands;
    // Another bake keeps the seed the level has, whatever is offered.
    CHECK(bakeBackgroundIslandsInto(definition, manifest, 32));
    CHECK(definition.backgroundIslands.seed == 31);
    CHECK(definition.backgroundIslands.islands == first);

    // What was baked is what the file holds and what the level opens with:
    // every number survives being written and read.
    const auto lines = Puzzle::serializeDefinition(definition);
    const Puzzle::Definition read = Puzzle::parseDefinition(lines, "baked");
    CHECK(read.backgroundIslands.seed == 31);
    CHECK(read.backgroundIslands.islands == first);
    CHECK(Puzzle::serializeDefinition(read) == lines);
    const Puzzle puzzle = Puzzle::loadFromDefinition(read, "baked");
    CHECK(first && puzzle.backgroundIslands() == *first);
    const RenderFrameData frame = openingFrame(read, manifest);
    CHECK(first && frame.backgroundIslandCount == first->size());
    for (std::size_t index = 0; index < frame.backgroundIslandCount; ++index) {
        CHECK(frame.backgroundIslands[index] == (*first)[index]);
    }

    // Changing the board moves the terrain, and the next bake follows it.
    Puzzle::Definition wider = board(13, 4);
    wider.backgroundIslands.seed = 31;
    CHECK(bakeBackgroundIslandsInto(wider, manifest, 0));
    CHECK(wider.backgroundIslands.islands != first);
}

void testBakingACampaignChangesEachPuzzleOnce(const AssetManifest& manifest)
{
    TEST("bakingACampaignChangesEachPuzzleOnce");
    const ScopedTestDirectory directory("sokoban-island-bake");
    const auto puzzles = directory.path() / "puzzles";
    std::filesystem::create_directories(puzzles);
    const auto write = [&](const char* name, const Puzzle::Definition& definition) {
        std::ofstream output(puzzles / name, std::ios::binary);
        for (const std::string& line : Puzzle::serializeDefinition(definition)) {
            output << line << '\n';
        }
    };
    write("small.scr", board(6, 4));
    write("large.scr", board(11, 6));
    Puzzle::Definition grounded = board(6, 4);
    grounded.levelType = LevelType::Grounded;
    write("grounded.scr", grounded);
    { std::ofstream(puzzles / "notes.txt", std::ios::binary) << "not a puzzle\n"; }
    { std::ofstream(puzzles / "broken.scr", std::ios::binary) << "@layer 0\n..\n"; }
    const std::string groundedText = textOf(puzzles / "grounded.scr");

    const BackgroundIslandBakeReport first = bakeCampaignBackgroundIslands(directory.path(), manifest);
    CHECK(first.puzzles == 4);
    CHECK(first.written == 2);
    CHECK(first.islands > 0);
    // The puzzle that does not load is reported, and left as it was.
    CHECK(first.failures.size() == 1);
    CHECK(textOf(puzzles / "broken.scr") == "@layer 0\n..\n");
    CHECK(textOf(puzzles / "grounded.scr") == groundedText);
    CHECK(textOf(puzzles / "notes.txt") == "not a puzzle\n");
    const Puzzle::Definition small = Puzzle::loadDefinitionFromFile(puzzles / "small.scr");
    CHECK(small.backgroundIslands.seed == backgroundIslandSeedFromName("small"));
    CHECK(small.backgroundIslands.islands.has_value());
    CHECK(small.backgroundIslands.islands ==
          bakeBackgroundIslands(board(6, 4), manifest, small.backgroundIslands.seed));
    const std::string smallText = textOf(puzzles / "small.scr");

    // Nothing has changed, so nothing is written.
    const BackgroundIslandBakeReport second = bakeCampaignBackgroundIslands(directory.path(), manifest);
    CHECK(second.puzzles == 4 && second.written == 0 && second.islands == first.islands);
    CHECK(textOf(puzzles / "small.scr") == smallText);

    // A campaign with no puzzles folder is a failure to report, not to throw.
    const ScopedTestDirectory empty("sokoban-island-bake-empty");
    const BackgroundIslandBakeReport missing = bakeCampaignBackgroundIslands(empty.path(), manifest);
    CHECK(missing.puzzles == 0 && missing.failures.size() == 1);
}

// The shipped puzzles are baked ahead of time (`sokoban
// --bake-background-islands`). An exact match with a fresh bake is not
// asked for: where an island's outline grazes the terrain, two compilers
// may round a sample to different sides. What is asked is what the bake is
// for.
void testEveryShippedPuzzleIsBaked(const AssetManifest& manifest, const std::filesystem::path& campaign)
{
    TEST("everyShippedPuzzleIsBaked");
    const BackgroundIslandBakeSettings settings;
    std::size_t puzzles = 0, islands = 0;
    for (const auto& file : std::filesystem::directory_iterator(campaign / "puzzles")) {
        if (file.path().extension() != ".scr") continue;
        ++puzzles;
        const Puzzle::Definition definition = Puzzle::loadDefinitionFromFile(file.path());
        const std::string name = file.path().filename().string();
        if (definition.levelType != LevelType::Floating) {
            CHECK_MESSAGE(!definition.backgroundIslands.islands, (name + ": a Grounded puzzle has islands").c_str());
            continue;
        }
        CHECK_MESSAGE(definition.backgroundIslands.islands.has_value(),
            (name + " has no @islands record: run sokoban --bake-background-islands").c_str());
        if (!definition.backgroundIslands.islands) continue;
        CHECK(definition.backgroundIslands.seed != 0);
        const RenderFrameData frame = openingFrame(definition, manifest);
        const IsoRenderLayout layout = isoRenderLayout(frame, settings.pictureExtent);
        const TerrainCoverMap cover = terrainCoverMap(
            frame, layout, settings.pictureExtent, settings.mapWidth, settings.mapHeight);
        CHECK(frame.backgroundIslandCount == definition.backgroundIslands.islands->size());
        const auto& baked = *definition.backgroundIslands.islands;
        for (std::size_t index = 0; index < baked.size(); ++index) {
            ++islands;
            const float share = backgroundIslandVisibleShare(baked[index], cover, layout, settings.pictureExtent);
            CHECK_MESSAGE(share >= settings.minimumVisibleShare * 0.6f,
                (name + " has an island behind its board: run sokoban --bake-background-islands").c_str());
            const auto box = backgroundIslandPictureBox(baked[index], layout, settings.pictureExtent);
            CHECK(box.has_value());
            for (std::size_t other = index + 1; box && other < baked.size(); ++other) {
                const auto next = backgroundIslandPictureBox(baked[other], layout, settings.pictureExtent);
                CHECK_MESSAGE(next && !box->within(*next, settings.gap * 0.5f),
                    (name + " has islands that overlap: run sokoban --bake-background-islands").c_str());
            }
        }
    }
    CHECK(puzzles > 0);
    CHECK(islands > 0);
}

} // namespace

int main()
{
    testTheCoverMapMarksWhatAnOutlineCovers();
    testPictureBoxesKnowWhenTheyAreTooClose();
    testSeedsFromNamesAreSteadyAndNeverZero();

    const auto root = configuredTestAssetRoot();
    if (root && std::filesystem::is_regular_file(*root / "manifest.json")) {
        const AssetManifest manifest = AssetManifest::loadFromFile(*root / "manifest.json");
        testEveryBakedIslandShowsPastTheBoard(manifest);
        testWhatALevelCannotShowGetsNoIslands(manifest);
        testALevelKeepsItsSeedAndItsIslandsInItsFile(manifest);
        testBakingACampaignChangesEachPuzzleOnce(manifest);
        const auto campaign = root->parent_path() / "campaign";
        if (std::filesystem::is_directory(campaign / "puzzles")) {
            testEveryShippedPuzzleIsBaked(manifest, campaign);
        }
    }

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "background_island_bake: " << checks << " checks passed\n";
    return 0;
}
