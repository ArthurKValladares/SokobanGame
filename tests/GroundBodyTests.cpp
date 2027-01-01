#include "TestHarness.hpp"
#include "TestAssetRoot.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/CliffWallGeometry.hpp"
#include "engine/FrameArena.hpp"
#include "engine/GroundBodyGeometry.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/Puzzle.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RenderAssetRequirements.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace sokoban;

Puzzle::GroundSplat splatMap(GroundBodySet body)
{
    return { .name = "Ground", .base = "GroundGrass", .detail = "GroundRock",
        .mask = "GroundSplatMap", .body = body, .rockColor = { 0.25f, 0.5f, 0.75f } };
}

GroundSplatTextures texturesFor(const AssetManifest& manifest, GroundBodySet body)
{
    const auto find = [&](std::string_view name) { return manifest.findTextureIdByName(name); };
    const auto splat = splatMap(body);
    return groundSplatTexturesForMaterials(find, splat.base, splat.detail, find(splat.mask),
        splat.texture2, splat.texture3, splat.body, splat.rockColor);
}

RenderFrameData::Tile cellTile(const AssetManifest& manifest, GridPosition3 cell,
    GroundBodySet body, TileType type = TileType::Ground)
{
    PresentationSettings settings;
    auto tile = tileVisual(type, cell, manifest, settings);
    tile.effect = RenderSurfaceEffect::GroundSplat;
    tile.groundSplat = texturesFor(manifest, body);
    return tile;
}

void testTilesKeepTheirOwnRock(const AssetManifest& manifest)
{
    TEST("tilesKeepTheirOwnRock");
    const GroundRock crags { GroundBodySet::Crags, { 0.25f, 0.5f, 0.75f } };
    const GroundRock earth { GroundBodySet::Earth, groundRockColors[1].color };
    Puzzle::Definition definition;
    definition.layers = { { "....", "...." }, { "    ", "C   " } };
    definition.layers[1][0][0] = tileTypeToChar(TileType::CliffWall);
    definition.groundSplats = { splatMap(GroundBodySet::Crags), splatMap(GroundBodySet::Boulders) };
    definition.groundSplats[1].name = "Path";
    definition.groundSplats[1].color = { 1, 0, 0 };
    PuzzleEditor editor;
    editor.loadDraft(definition);
    const auto rockAt = [&](GridPosition3 cell) { return editor.groundRockAt(cell); };

    // Nothing chosen: a repainted tile keeps following its map.
    editor.setSelectedTile(TileType::Ground);
    CHECK(rockAt({ 0, 0, 0 }) == crags && editor.selectedGroundRock() == crags);
    CHECK(!editor.paintCell({ 0, 0, 0 }) && editor.groundPaint().empty());

    editor.setSelectedGroundRock(earth);
    CHECK(editor.paintCell({ 1, 0, 0 }) && !editor.paintCell({ 1, 0, 0 }));
    CHECK(rockAt({ 1, 0, 0 }) == earth && rockAt({ 0, 0, 0 }) == crags);
    CHECK(editor.tryUndoEdit() && rockAt({ 1, 0, 0 }) == crags && editor.tryRedoEdit());

    // Painting another map on the top leaves the rock, both ways.
    editor.selectGroundSplat(1);
    CHECK(editor.paintGroundSplat({ 0, 0, 0 }) && editor.paintGroundSplat({ 1, 0, 0 }));
    CHECK(rockAt({ 0, 0, 0 }) == crags && rockAt({ 1, 0, 0 }) == earth);
    CHECK(editor.removeGroundSplat(1));
    CHECK(rockAt({ 0, 0, 0 }) == crags && rockAt({ 1, 0, 0 }) == earth);
    CHECK(editor.groundPaint().size() == 1);

    // Files, and boards without any map.
    const auto saved = editor.documentDefinition();
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(saved), "rock").groundPaint == saved.groundPaint);
    CHECK(Puzzle::loadFromDefinition(saved, "rock").groundPaint() == saved.groundPaint);

    // The eyedropper, moving, and copying to a board of another rock.
    CHECK(editor.pickTile({ 2, 1, 0 }) && editor.selectedGroundRock() == crags);
    CHECK(editor.pickTile({ 1, 0, 0 }) && editor.selectedGroundRock() == earth);
    const auto copied = editor.copyRegion({ 0, 0, 0 }, { 1, 0, 0 });
    PuzzleEditor other;
    other.newDocument(4, 4, false);
    CHECK(copied && other.pasteRegion({ 2, 2, 0 }, *copied));
    CHECK((other.groundRockAt({ 2, 2, 0 }) == crags && other.groundRockAt({ 3, 2, 0 }) == earth));
    CHECK(other.groundPaint().size() == 2);
    other.setSelectedTile(TileType::Ground);
    CHECK(other.selectedGroundRock() == GroundRock {});
    CHECK(other.paintCell({ 2, 2, 0 }) && other.groundPaint().size() == 1);

    // Every tile of one kind, leaving the other.
    CHECK(editor.applySelectedGroundRock(false) && !editor.applySelectedGroundRock(false));
    CHECK(rockAt({ 3, 1, 0 }) == earth && rockAt({ 0, 0, 1 }) == crags);
    editor.setSelectedGroundRock({ GroundBodySet::Classic, earth.color });
    CHECK(editor.applySelectedGroundRock(true) && rockAt({ 0, 0, 1 }) == GroundRock {});

    // A tile that is gone leaves no rock behind.
    CHECK(editor.eraseCell({ 0, 0, 1 }));
    CHECK(std::ranges::none_of(editor.groundPaint(), [](const auto& paint) { return paint.cell.z == 1; }));

    // A board without maps still loads the rock its tiles chose.
    Puzzle::Definition plain;
    plain.layers = { { "..", ".." }, { "C ", "  " } };
    const auto needs = [&] {
        return renderAssetRequirementsForPuzzle(Puzzle::loadFromDefinition(plain, "plain"), manifest)
            .contains(manifest.textureIdByName("GroundBodyEarth"));
    };
    CHECK(!needs());
    plain.groundPaint = { { .cell = { 1, 1, 0 }, .splat = {}, .rock = earth } };
    CHECK(needs());

    auto bad = definition;
    bad.groundPaint = { { .cell = { 0, 0, 0 } } };
    bool threw = false;
    try { Puzzle::validateGroundSplats(bad, "bad"); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);
}

void testBoardFilesKeepTheBody()
{
    TEST("boardFilesKeepTheBody");
    Puzzle::Definition definition;
    definition.layers = { { "..", ".." }, { "C ", "  " } };
    definition.groundSplats = { splatMap(GroundBodySet::Crags) };
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "body").groundSplats == definition.groundSplats);

    definition.groundSplats[0].body = GroundBodySet::Classic;
    definition.groundSplats[0].rockColor = defaultGroundRockColor;
    for (const auto& line : Puzzle::serializeDefinition(definition)) {
        CHECK(line.find("\"body\"") == std::string::npos);
        CHECK(line.find("\"rock\"") == std::string::npos);
    }

    const auto rejects = [&](std::string_view from, std::string_view to) {
        auto edited = lines;
        for (auto& line : edited) {
            const auto at = line.find(from);
            if (at != std::string::npos) line.replace(at, from.size(), to);
        }
        CHECK(edited != lines);
        bool threw = false;
        try {
            (void)Puzzle::parseDefinition(edited, "bad body");
        } catch (const std::runtime_error&) {
            threw = true;
        }
        CHECK(threw);
    };
    rejects("\"crags\"", "\"marzipan\"");
    rejects("[0.25,0.5,0.75]", "[0.25,0.5,1.75]");
}

void testManifestSuppliesEverySet(const AssetManifest& manifest)
{
    TEST("manifestSuppliesEverySet");
    for (const GroundBodySet set : groundBodySets) {
        CHECK(groundBodySetFromKey(groundBodySetKey(set)) == set);
        const auto textures = texturesFor(manifest, set);
        CHECK(textures.hasBody() == (set != GroundBodySet::Classic));
        if (set == GroundBodySet::Classic) continue;
        for (const RenderTexture map :
            { textures.rock, textures.rockNormal, textures.rockOrm, textures.rockHeight }) {
            CHECK(!map.isNone());
            if (!map.isNone()) CHECK(manifest.textures()[map.index()].tiling);
        }
        CHECK(manifest.textures()[textures.rockHeight.index()].colorSpace == TextureColorSpace::Linear);
    }
    CHECK(!groundBodySetFromKey("marzipan"));
    CHECK(packGroundRockColor({ 1, 1, 1 }) == 16777215.0f);
    CHECK(packGroundRockColor({ 1, 0, 0 }) == 255.0f);
}

void testNeighboursAndSupport(const AssetManifest& manifest)
{
    TEST("neighboursAndSupport");
    using Set = GroundBodySet;
    // An L of ledges with a storey on its corner, a crag and a cliff beside it.
    std::vector tiles {
        cellTile(manifest, { 0, 0, 0 }, Set::Ledges), cellTile(manifest, { 1, 0, 0 }, Set::Ledges),
        cellTile(manifest, { 0, 1, 0 }, Set::Ledges), cellTile(manifest, { 0, 0, 1 }, Set::Ledges),
        cellTile(manifest, { 1, 1, 0 }, Set::Crags),
        cellTile(manifest, { 2, 0, 0 }, Set::Ledges, TileType::CliffWall),
        cellTile(manifest, { 1, 2, 0 }, Set::Classic),
    };
    processGroundBodyGeometry(tiles);
    CHECK(tiles[0].groundBody && !tiles[0].groundModule && tiles[0].model.isCube());
    // East and south, and nothing across the corner: another set is there.
    CHECK(tiles[0].groundBodyNeighbors == (groundEastSide | groundSouthSide));
    CHECK(!tiles[0].groundBodyCapped);
    CHECK(tiles[0].groundModuleBottom);
    CHECK(tiles[1].groundBodyNeighbors == (groundWestSide | (1U << 7)));
    CHECK(tiles[2].groundBodyNeighbors == (groundNorthSide | (1U << 5)));
    CHECK(tiles[1].groundModuleSideMask == (groundAllSides & ~groundWestSide));
    CHECK(tiles[1].groundBodyCapped);
    CHECK(tiles[3].groundBodyCapped && !tiles[3].groundModuleBottom);
    CHECK(tiles[4].groundBodyNeighbors == 0);
    // The crag stands flush against every ledge and the kit cell around it,
    // and they against it; ground beside a cliff of its own set does not.
    CHECK(tiles[4].groundBodyMet == (groundNorthSide | groundWestSide | groundSouthSide | (1U << 4) | (1U << 5)));
    CHECK(tiles[0].groundBodyMet == (1U << 6));
    CHECK(tiles[1].groundBodyMet == groundSouthSide);
    CHECK(tiles[3].groundBodyMet == 0);
    CHECK(tiles[5].groundBodyCliff && !tiles[5].cliffWall && tiles[5].groundBodyNeighbors == 0);
    CHECK(!tiles[5].groundModuleBottom);
    CHECK(!tiles[6].groundBody && tiles[6].groundModule);

    // Follow another form of the same rock through a stack. A different
    // material or a continuation of the same form needs no shading blend.
    std::vector stack {
        cellTile(manifest, { 0, 0, 0 }, Set::Earth),
        cellTile(manifest, { 0, 0, 1 }, Set::Earth, TileType::CliffWall),
        cellTile(manifest, { 0, 0, 2 }, Set::Earth, TileType::CliffWall),
        cellTile(manifest, { 0, 0, 3 }, Set::Earth),
        cellTile(manifest, { 0, 0, 4 }, Set::Crags, TileType::CliffWall),
    };
    processGroundBodyGeometry(stack);
    CHECK(!stack[0].groundBodyBlendBelow && stack[1].groundBodyBlendBelow);
    CHECK(!stack[2].groundBodyBlendBelow && stack[3].groundBodyBlendBelow);
    CHECK(!stack[4].groundBodyBlendBelow);
    const auto flags = packGroundBodyFlags(0, GroundBodyFace::South, false, true, false,
        Set::Earth, false, 0xA5, stack[1].groundBodyBlendBelow);
    CHECK((flags & (1U << 18U)) != 0 && (flags >> groundBodyMetShift) == 0xA5);

    // Only the crag hangs, in the air, behind blocks a layer lower.
    std::vector hanging {
        cellTile(manifest, { 1, 1, 1 }, Set::Crags),
        cellTile(manifest, { 1, 2, 0 }, Set::Ledges),
        cellTile(manifest, { 0, 1, 0 }, Set::Classic),
        cellTile(manifest, { 2, 1, 0 }, Set::Classic),
    };
    hanging[3].renderableId = 7;
    processGroundBodyGeometry(hanging);
    CHECK(hanging[0].groundModuleBottom && hanging[0].groundBodyCapped);
    CHECK(hanging[0].groundBodyAbutted == (groundSouthSide | groundWestSide));
    CHECK(hanging[1].groundBodyAbutted == 0);
    // A kit cell overhead covers nothing: only another body closes a top.
    CHECK(hanging[1].groundBodyCapped);

    const auto once = tiles;
    processGroundBodyGeometry(tiles);
    CHECK(tiles == once);
    // The kits leave bodies alone and close themselves against them.
    processCliffWallGeometry(tiles, manifest);
    processGroundTileGeometry(tiles, manifest);
    CHECK(std::equal(tiles.begin(), tiles.begin() + 6, once.begin()));
    CHECK(tiles[6].groundModuleSideMask == groundAllSides);

    // Without the set's textures the kit still draws the cell.
    auto missing = cellTile(manifest, { 0, 0, 0 }, Set::Ledges);
    missing.groundSplat->rock = noTexture;
    processGroundBodyGeometry({ &missing, 1 });
    CHECK(!missing.groundBody && missing.groundModule);

    // Overlapping cells contribute both kinds. Preview tiles read the
    // neighbourhood without concealing any of it, even with no scratch.
    std::vector overlap {
        cellTile(manifest, { -2, -1, 0 }, Set::Crags),
        cellTile(manifest, { -1, -1, 0 }, Set::Crags),
        cellTile(manifest, { -1, -1, 0 }, Set::Earth),
        cellTile(manifest, { 0, -1, 0 }, Set::Earth),
        cellTile(manifest, { -2, -2, 0 }, Set::Crags),
    };
    overlap.back().isEditorPreview = true;
    auto fallback = overlap;
    FrameArena scratch("body neighbours", 1024);
    processGroundBodyGeometry(overlap, &scratch);
    CHECK(!scratch.exhausted());
    CHECK(overlap.front().groundBodyNeighbors == groundEastSide);
    CHECK(overlap[3].groundBodyNeighbors == groundWestSide);
    CHECK((overlap.back().groundBodyNeighbors & groundSouthSide) != 0);
    FrameArena tiny("body neighbours without scratch", 1);
    processGroundBodyGeometry(fallback, &tiny);
    CHECK(tiny.exhausted());
    CHECK(fallback == overlap);
}

void testGridDrawsTheSameTriangles()
{
    TEST("gridDrawsTheSameTriangles");
    // The unindexed vertex shader visited the six corners in this order.
    constexpr std::array<uint32_t, 6> dx { 0, 1, 1, 0, 1, 0 };
    constexpr std::array<uint32_t, 6> dy { 0, 0, 1, 0, 1, 1 };
    constexpr uint32_t stride = groundBodyGrid + 1;
    CHECK(groundBodyGridIndices.size() == groundBodyGrid * groundBodyGrid * 6);
    for (std::size_t i = 0; i < groundBodyGridIndices.size(); ++i) {
        const auto index = groundBodyGridIndices[i];
        const auto quad = i / 6;
        CHECK(index % stride == quad % groundBodyGrid + dx[i % 6]);
        CHECK(index / stride == quad / groundBodyGrid + dy[i % 6]);
    }
}

void testPreparedFaces(const AssetManifest& manifest)
{
    TEST("preparedFaces");
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 3;
    frame.boardHeight = 3;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) frame.tiles.push_back(cellTile(manifest, { x, y, 0 }, GroundBodySet::Earth));
    }
    processGroundBodyGeometry({ frame.tiles.data(), frame.tiles.size() });
    PreparedRenderScene scene;
    IsoScenePreparer {}.prepare(frame, { 1280, 720 }, scene);
    const std::set<std::size_t> drawn(scene.opaqueFaceIndices.begin(), scene.opaqueFaceIndices.end());
    std::size_t tops = 0;
    std::size_t sides = 0;
    std::size_t fringes = 0;
    std::size_t flat = 0;
    for (std::size_t index = 0; index < scene.isoFaces.size(); ++index) {
        const auto& face = scene.isoFaces[index];
        if (face.material == PreparedSurfaceMaterial::GroundBody) {
            CHECK(drawn.contains(index));
            CHECK(!face.pickable);
            CHECK((face.groundBodyFlags >> 14U) == static_cast<uint32_t>(GroundBodySet::Earth));
            if (((face.groundBodyFlags >> 8U) & 7U) == 0) ++tops;
            else if (face.groundBodyFlags & (1U << 13U)) ++fringes;
            else ++sides;
        } else if (drawn.contains(index)) {
            // Walled in all round, the middle cell needs only its flat top.
            CHECK(face.material == PreparedSurfaceMaterial::GroundSplat);
            CHECK((face.cell == GridPosition3 { 1, 1, 0 }));
            ++flat;
        }
    }
    CHECK(tops == 8);
    CHECK(flat == 1);
    CHECK(sides >= 3 && fringes == sides);
    // The displaced top is still a surface the brush can hit.
    CHECK(IsoScenePreparer {}.pickGroundPoint(scene, { 640, 360 }, { 1280, 720 }).has_value());
}

void testOnlyTheLowestRockHangsRagged(const AssetManifest& manifest)
{
    TEST("only the lowest rock hangs ragged, and what closes a gap stays");
    const auto southFringe = [&](bool aboveLowest, bool blockInFront) {
        RenderFrameData frame;
        frame.viewMode = RenderViewMode::Isometric3D;
        frame.boardWidth = frame.boardHeight = 3;
        auto raised = cellTile(manifest, { 1, 1, 2 }, GroundBodySet::Earth);
        raised.groundAboveLowest = aboveLowest;
        frame.tiles.push_back(raised);
        frame.tiles.push_back(cellTile(manifest, { 1, 2, blockInFront ? 1 : 0 }, GroundBodySet::Earth));
        processGroundBodyGeometry({ frame.tiles.data(), frame.tiles.size() });
        PreparedRenderScene scene;
        IsoScenePreparer {}.prepare(frame, { 1280, 720 }, scene);
        return std::ranges::any_of(scene.isoFaces, [](const PreparedIsoFace& face) {
            return face.material == PreparedSurfaceMaterial::GroundBody && (face.cell == GridPosition3 { 1, 1, 2 }) &&
                (face.groundBodyFlags & (1U << 13U)) != 0 &&
                ((face.groundBodyFlags >> 8U) & 7U) == static_cast<uint32_t>(GroundBodyFace::South);
        });
    };
    CHECK(southFringe(false, false));
    CHECK(!southFringe(true, false));

    // A wall in front of a ledge closes the view past it. Ferns and a lever do not.
    const auto abutted = [&](const RenderFrameData::Tile& inFront) {
        std::vector tiles { cellTile(manifest, { 1, 1, 2 }, GroundBodySet::Earth), inFront };
        processGroundBodyGeometry(tiles);
        return tiles[0].groundBodyAbutted;
    };
    constexpr GridPosition3 front { 1, 2, 1 };
    CHECK(abutted(tileVisual(TileType::Wall, front, manifest, {})) == groundSouthSide);
    RenderFrameData::Tile thing {
        .cell = front, .position = { 1.0f, 2.0f }, .color = { 1, 1, 1, 1 }, .baseElevation = 1.0f, .height = 1.0f };
    CHECK(abutted(thing) == 0);
    thing.terrain = true;
    CHECK(abutted(thing) == groundSouthSide);
    CHECK(southFringe(true, true));
}

void testRequirements(const AssetManifest& manifest)
{
    TEST("requirements");
    Puzzle::Definition definition;
    definition.layers = { { "...", "..." }, { "C  ", " u " } };
    const auto planned = [&](GroundBodySet body) {
        definition.groundSplats = { splatMap(body) };
        return renderAssetRequirementsForPuzzle(Puzzle::loadFromDefinition(definition, "bodies"), manifest);
    };
    const auto kitModels = [&](const RenderAssetRequirements& requirements) {
        return std::ranges::count_if(manifest.models(), [&](const auto& model) {
            return (model.name.starts_with("Ground") || model.name.starts_with("CliffWall")) &&
                requirements.contains(*manifest.findModelIdByName(model.name));
        });
    };
    const auto height = manifest.textureIdByName("GroundBodyBouldersHeight");
    const auto classic = planned(GroundBodySet::Classic);
    const auto boulders = planned(GroundBodySet::Boulders);
    CHECK(!classic.contains(height));
    CHECK(boulders.contains(height));
    CHECK(kitModels(boulders) < kitModels(classic));
}

} // namespace

int main()
{
    const AssetManifest manifest =
        AssetManifest::loadFromFile(testAssetRoot() / "manifest.json");
    testBoardFilesKeepTheBody();
    testTilesKeepTheirOwnRock(manifest);
    testManifestSuppliesEverySet(manifest);
    testNeighboursAndSupport(manifest);
    testGridDrawsTheSameTriangles();
    testPreparedFaces(manifest);
    testOnlyTheLowestRockHangsRagged(manifest);
    testRequirements(manifest);
    if (failures != 0) {
        std::cerr << "GroundBodyTests: " << failures << " checks failed\n";
        return 1;
    }
    std::cout << "GroundBodyTests passed (" << checks << " checks)\n";
    return 0;
}
