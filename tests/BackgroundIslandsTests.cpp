// The islands that float below the board as scenery: that a seed and a view
// always give the same field, that seeds differ, that an island keeps its
// place while the camera moves, that every island lies in its layer and well
// below the board, and that the settings switch islands and trees off; that
// a level's baked islands are drawn where they were baked; that every tree
// stands where its roots lie on the stone; that two islands of the world
// grid cannot touch; that the shader and the script that builds the models
// give the materials the same numbers; that some islands, and only some,
// have a waterfall, pouring from a pond on a side the viewer can see; and
// that every biome has its models, grows its small plants, moves no island
// and pours what its ponds hold.
//
// The settings are this file's own, so retuning BackgroundIslandsConfig.hpp
// does not move it.

#include "TestHarness.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/render/BackgroundIslandCatalog.hpp"
#include "engine/render/BackgroundIslands.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

// A camera above a board at the origin, looking down the way the game does.
BackgroundIslandView viewOver(Vec2 target)
{
    BackgroundIslandView view;
    view.eye = { target.x, target.y + 8.0f, 14.0f };
    const std::array<Vec2, 4> corners { Vec2 { -0.5f, -0.3f }, Vec2 { 0.5f, -0.3f },
        Vec2 { 0.5f, 0.3f }, Vec2 { -0.5f, 0.3f } };
    for (std::size_t index = 0; index < corners.size(); ++index) {
        view.cornerRays[index] = normalizeOr(
            Vec3 { corners[index].x, -0.5f + corners[index].y, -1.0f }, Vec3 { 0.0f, 0.0f, -1.0f });
    }
    return view;
}

// Nothing rises or falls, and no island has a waterfall or the pond it
// pours from unless a test asks for them.
BackgroundIslandSettings still()
{
    return { .density = 1.0f, .farDensity = 1.0f, .treeShare = 0.5f, .bob = 0.0f,
        .waterfallShare = 0.0f };
}

Vec3 placeOf(const BackgroundIslandDraw& draw)
{
    return { draw.worldFromModel.values[12], draw.worldFromModel.values[13],
        draw.worldFromModel.values[14] };
}

bool sameField(const BackgroundIslandField& a, const BackgroundIslandField& b)
{
    if (a.draws.size() != b.draws.size() || a.mistSphereCount != b.mistSphereCount ||
        a.waterfalls.size() != b.waterfalls.size()) {
        return false;
    }
    for (std::size_t index = 0; index < a.draws.size(); ++index) {
        if (a.draws[index].model != b.draws[index].model ||
            !(a.draws[index].worldFromModel == b.draws[index].worldFromModel)) {
            return false;
        }
    }
    for (std::size_t index = 0; index < a.waterfalls.size(); ++index) {
        if (!(a.waterfalls[index].worldFromFall == b.waterfalls[index].worldFromFall) ||
            a.waterfalls[index].fall != b.waterfalls[index].fall ||
            a.waterfalls[index].width != b.waterfalls[index].width) {
            return false;
        }
    }
    return true;
}

void testTheSameSeedAndViewGiveTheSameField()
{
    BackgroundIslandField first;
    BackgroundIslandField second;
    placeBackgroundIslands(7, viewOver({ 3.0f, 2.0f }), 12.5f, still(), first);
    placeBackgroundIslands(7, viewOver({ 3.0f, 2.0f }), 12.5f, still(), second);
    CHECK(!first.draws.empty());
    CHECK(first.islandCount > 0);
    CHECK(sameField(first, second));

    BackgroundIslandField other;
    placeBackgroundIslands(8, viewOver({ 3.0f, 2.0f }), 12.5f, still(), other);
    CHECK(!sameField(first, other));
}

void testEveryIslandLiesInItsLayerBelowTheBoard()
{
    BackgroundIslandField field;
    placeBackgroundIslands(21, viewOver({ 0.0f, 0.0f }), 0.0f, still(), field);
    CHECK(field.mistSphereCount > 0);
    CHECK(field.mistSphereCount <= field.mistSpheres.size());
    const auto& names = backgroundIslandModelNames();
    for (const BackgroundIslandDraw& draw : field.draws) {
        CHECK(draw.model < names.size());
        CHECK(!names[draw.model].empty());
        CHECK(draw.sphere.w > 0.0f);
        // The island a part belongs to has its rim in a layer; with the
        // tallest peak and the largest scale it still ends below the board.
        CHECK(draw.sphere.z <= backgroundIslandNearestHeight + 1.0e-3f);
        CHECK(draw.sphere.z >= backgroundIslandFarthestHeight - 1.0e-3f);
        CHECK(draw.seed >= 0.0f && draw.seed < 1.0f);
        CHECK(draw.scale > 0.0f);
    }
    for (const auto& island : backgroundIslandCatalog::islands) {
        CHECK(backgroundIslandNearestHeight + island.peak * 1.25f + 4.0f < 0.0f);
    }
}

void testAnIslandKeepsItsPlaceWhileTheCameraMoves()
{
    BackgroundIslandField here;
    BackgroundIslandField there;
    placeBackgroundIslands(33, viewOver({ 0.0f, 0.0f }), 0.0f, still(), here);
    placeBackgroundIslands(33, viewOver({ 6.0f, -4.0f }), 0.0f, still(), there);
    // Whatever both views hold stands at the same place in each.
    std::size_t shared = 0;
    for (const BackgroundIslandDraw& a : here.draws) {
        for (const BackgroundIslandDraw& b : there.draws) {
            if (a.model == b.model && a.worldFromModel == b.worldFromModel) {
                ++shared;
                break;
            }
        }
    }
    CHECK(shared > 0);
    // And an island's rise and fall moves nothing sideways.
    BackgroundIslandSettings bobbing = still();
    bobbing.bob = 0.5f;
    BackgroundIslandField early;
    BackgroundIslandField late;
    placeBackgroundIslands(33, viewOver({ 0.0f, 0.0f }), 1.0f, bobbing, early);
    placeBackgroundIslands(33, viewOver({ 0.0f, 0.0f }), 9.0f, bobbing, late);
    CHECK(early.draws.size() == late.draws.size());
    bool moved = false;
    for (std::size_t index = 0; index < std::min(early.draws.size(), late.draws.size()); ++index) {
        const Vec3 a = placeOf(early.draws[index]);
        const Vec3 b = placeOf(late.draws[index]);
        CHECK(std::abs(a.x - b.x) < 1.0e-3f && std::abs(a.y - b.y) < 1.0e-3f);
        CHECK(std::abs(a.z - b.z) <= 2.0f * 0.5f * 1.9f * 1.6f + 1.0e-3f);
        moved = moved || std::abs(a.z - b.z) > 1.0e-4f;
    }
    CHECK(moved);
}

void testTheSettingsSwitchIslandsAndTreesOff()
{
    BackgroundIslandSettings none = still();
    none.density = 0.0f;
    none.farDensity = 0.0f;
    BackgroundIslandField empty;
    placeBackgroundIslands(5, viewOver({ 0.0f, 0.0f }), 0.0f, none, empty);
    CHECK(empty.draws.empty());
    CHECK(empty.mistSphereCount == 0);

    BackgroundIslandSettings bare = still();
    bare.farDensity = 0.0f;
    bare.treeShare = 0.0f;
    BackgroundIslandField treeless;
    placeBackgroundIslands(5, viewOver({ 0.0f, 0.0f }), 0.0f, bare, treeless);
    // A near island without trees is its body and its rocks.
    CHECK(treeless.draws.size() == treeless.islandCount * 2U);
    BackgroundIslandField wooded;
    placeBackgroundIslands(5, viewOver({ 0.0f, 0.0f }), 0.0f,
        { .density = 1.0f, .farDensity = 0.0f, .treeShare = 1.0f, .bob = 0.0f }, wooded);
    CHECK(wooded.draws.size() > treeless.draws.size());
}

// A baked island on the ray through the middle of viewOver's picture.
BackgroundIsland bakedUnder(Vec2 target, float height, uint32_t key)
{
    const float below = 14.0f - height;
    return {
        .position = { target.x, target.y + 8.0f - 0.5f * below, height },
        .yawDegrees = 40.0f,
        .scale = 1.0f,
        .kind = 0,
        .farCopy = false,
        .key = key,
    };
}

void testBakedIslandsAreDrawnWhereTheyWereBaked()
{
    const Vec2 target { 3.0f, 2.0f };
    const std::array baked {
        bakedUnder(target, -40.0f, 11),
        BackgroundIsland { .position = { 500.0f, 0.0f, -40.0f }, .kind = 1, .key = 12 },
    };
    BackgroundIslandField field;
    expandBackgroundIslands(baked, viewOver(target), 0.0f, still(), field);
    // The one in the picture is drawn with its parts; the one far outside
    // it is left out.
    CHECK(field.islandCount == 1);
    CHECK(field.mistSphereCount == 1);
    CHECK(!field.draws.empty());
    for (const BackgroundIslandDraw& draw : field.draws) {
        CHECK(std::abs(draw.sphere.x - baked[0].position.x) < 1.0e-3f);
        CHECK(std::abs(draw.sphere.y - baked[0].position.y) < 1.0e-3f);
    }
    // The same islands give the same field, and nothing about the camera
    // moves an island: only what is in view changes.
    BackgroundIslandField again;
    expandBackgroundIslands(baked, viewOver(target), 0.0f, still(), again);
    CHECK(sameField(field, again));
    BackgroundIslandField nudged;
    expandBackgroundIslands(baked, viewOver(target + Vec2 { 1.5f, -1.0f }), 0.0f, still(), nudged);
    CHECK(sameField(field, nudged));

    // Its whole island is one model when it was baked as a far copy.
    std::array farAway { baked[0] };
    farAway[0].farCopy = true;
    BackgroundIslandField merged;
    expandBackgroundIslands(farAway, viewOver(target), 0.0f, still(), merged);
    CHECK(merged.islandCount == 1 && merged.draws.size() == 1);

    // An island keeps its rocks' drift and its rise and fall by its key.
    BackgroundIslandSettings bobbing = still();
    bobbing.bob = 0.5f;
    std::array other { baked[0] };
    other[0].key = 99;
    BackgroundIslandField one;
    BackgroundIslandField two;
    expandBackgroundIslands(std::span { baked }.first(1), viewOver(target), 3.0f, bobbing, one);
    expandBackgroundIslands(other, viewOver(target), 3.0f, bobbing, two);
    CHECK(!one.draws.empty() && !two.draws.empty());
    if (!one.draws.empty() && !two.draws.empty()) {
        CHECK(one.draws.front().seed != two.draws.front().seed);
        CHECK(placeOf(one.draws.front()).z != placeOf(two.draws.front()).z);
    }

    // A kind there is no model for, a level with no islands, and islands
    // switched off all draw nothing.
    const std::array unknown { BackgroundIsland { .position = baked[0].position, .kind = 200 } };
    BackgroundIslandField none;
    expandBackgroundIslands(unknown, viewOver(target), 0.0f, still(), none);
    CHECK(none.draws.empty() && none.islandCount == 0);
    expandBackgroundIslands({}, viewOver(target), 0.0f, still(), none);
    CHECK(none.draws.empty() && none.mistSphereCount == 0);
    BackgroundIslandSettings off = still();
    off.density = 0.0f;
    off.farDensity = 0.0f;
    BackgroundIslandField unaffected;
    expandBackgroundIslands(baked, viewOver(target), 0.0f, off, unaffected);
    // Density thins the world grid; a baked level's islands are its own.
    CHECK(unaffected.islandCount == 1);
}

// A tree's roots are part of its model and go over an edge `rootReach` from
// its trunk, on its +X side. They lie on the island only if the tree stands
// that far from an edge of the column it is on and faces it.
void testEveryTreeStandsBesideAnEdgeOfItsColumn()
{
    namespace catalog = backgroundIslandCatalog;
    const Vec2 target { 3.0f, 2.0f };
    std::size_t trees = 0, onOpenSides = 0;
    for (uint8_t kind = 0; kind < catalog::islands.size(); ++kind) {
        const catalog::Island& source = catalog::islands[kind];
        for (uint32_t key = 1; key <= 12; ++key) {
            // Unturned and at scale one, so the island's space is the
            // world's but for where it is.
            BackgroundIsland island = bakedUnder(target, -40.0f, key * 7919U);
            island.kind = kind;
            island.yawDegrees = 0.0f;
            BackgroundIslandSettings wooded = still();
            wooded.treeShare = 1.0f;
            BackgroundIslandField field;
            expandBackgroundIslands(std::span { &island, 1 }, viewOver(target), 0.0f, wooded, field);
            // The body and the rocks, then a draw for each tree.
            CHECK(field.draws.size() > 2);
            for (std::size_t index = 2; index < field.draws.size(); ++index) {
                const Mat4& placed = field.draws[index].worldFromModel;
                const Vec2 foot { placed.values[12] - island.position.x,
                    placed.values[13] - island.position.y };
                const float scale = std::sqrt(placed.values[0] * placed.values[0] +
                    placed.values[1] * placed.values[1]);
                const Vec2 out { placed.values[0] / scale, placed.values[1] / scale };
                // It faces squarely along X or along Y.
                CHECK(std::abs(std::abs(out.x) + std::abs(out.y) - 1.0f) < 1.0e-4f);
                CHECK(std::min(std::abs(out.x), std::abs(out.y)) < 1.0e-4f);
                // The column it is on: the only one its foot is over.
                const catalog::Anchor* column = nullptr;
                std::size_t columns = 0;
                for (uint32_t place = 0; place < source.anchorCount; ++place) {
                    const catalog::Anchor& anchor = source.anchors[place];
                    if (std::abs(foot.x - anchor.x) < anchor.half &&
                        std::abs(foot.y - anchor.y) < anchor.half) {
                        column = &anchor;
                        ++columns;
                    }
                }
                CHECK(columns == 1);
                if (!column) {
                    continue;
                }
                ++trees;
                // The edge it faces is where its roots turn down.
                const float toEdge = column->half -
                    ((foot.x - column->x) * out.x + (foot.y - column->y) * out.y);
                CHECK(std::abs(toEdge - catalog::rootReach * scale) < 2.0e-3f);
                // And where it could choose, the ground falls away there.
                const std::size_t side = std::abs(out.x) > 0.5f
                    ? (out.x > 0.0f ? 0U : 2U) : (out.y > 0.0f ? 1U : 3U);
                const float deepest = *std::max_element(
                    std::begin(column->drop), std::end(column->drop));
                if (deepest >= catalog::openDrop) {
                    CHECK(column->drop[side] >= catalog::openDrop);
                    ++onOpenSides;
                }
                // It stands on the stone, at the height of the top there.
                const float top = column->z + column->leanX * (foot.x - column->x) +
                    column->leanY * (foot.y - column->y);
                CHECK(std::abs(placed.values[14] - island.position.z - top) < 2.0e-3f);
            }
        }
        for (uint32_t place = 0; place < source.anchorCount; ++place) {
            const catalog::Anchor& anchor = source.anchors[place];
            CHECK(anchor.half > 0.0f);
            // The largest tree's roots still reach an edge from on the column.
            CHECK(catalog::rootReach * 1.6f * source.cell < anchor.half * 2.0f - 0.2f * source.cell);
            for (const float drop : anchor.drop) {
                CHECK(drop >= 0.0f);
            }
        }
    }
    CHECK(trees > 100);
    CHECK(onOpenSides > trees / 2);
}

// An island that has a waterfall has a pond, on one of the places the
// catalogue gives its kind, with the gap in its bank toward a side that
// looks at the viewer; the fall begins where the pond's water ends, as wide
// as that gap, and no tree stands on the pond's column.
void testAWaterfallPoursFromAPondTheViewerSees()
{
    namespace catalog = backgroundIslandCatalog;
    const Vec2 target { 3.0f, 2.0f };
    // viewOver looks toward -Y and down: its viewer is toward +Y.
    const BackgroundIslandView view = viewOver(target);
    BackgroundIslandSettings wet = still();
    wet.waterfallShare = 1.0f;
    wet.treeShare = 1.0f;
    const auto& names = backgroundIslandModelNames();
    std::size_t falls = 0, squareOn = 0, aslant = 0;
    for (uint8_t kind = 0; kind < catalog::islands.size(); ++kind) {
        const catalog::Island& source = catalog::islands[kind];
        for (uint32_t key = 1; key <= 40; ++key) {
            BackgroundIsland island = bakedUnder(target, -40.0f, key * 7919U);
            island.kind = kind;
            // Every kind has a place whose side faces +Y unturned, so each
            // of these has a side toward the viewer.
            island.yawDegrees = key % 2U == 0U ? 0.0f : 30.0f;
            island.scale = key % 3U == 0U ? 1.5f : 1.0f;
            island.farCopy = key % 5U == 0U;
            BackgroundIslandField field;
            expandBackgroundIslands(std::span { &island, 1 }, view, 0.0f, wet, field);
            CHECK(field.waterfalls.size() == 1);
            if (field.waterfalls.size() != 1 || field.draws.empty()) {
                continue;
            }
            ++falls;
            const BackgroundIslandWaterfall& waterfall = field.waterfalls.front();
            const Mat4& placed = waterfall.worldFromFall;
            CHECK(waterfall.seed == field.draws.front().seed);
            CHECK(waterfall.sphere.w == field.draws.front().sphere.w);
            // Its space is the island's, turned: scaled like it and upright.
            CHECK(std::abs(placed.values[10] - island.scale) < 1.0e-4f);
            CHECK(std::abs(placed.values[2]) < 1.0e-5f && std::abs(placed.values[6]) < 1.0e-5f);
            CHECK(std::abs(placed.values[8]) < 1.0e-5f && std::abs(placed.values[9]) < 1.0e-5f);
            // Back into the island's own space.
            const float yaw = island.yawDegrees * (3.14159265f / 180.0f);
            const auto unturned = [&](Vec2 world) {
                return Vec2 { world.x * std::cos(yaw) + world.y * std::sin(yaw),
                    -world.x * std::sin(yaw) + world.y * std::cos(yaw) };
            };
            const auto inIsland = [&](const Mat4& matrix) {
                const Vec2 flat = unturned(Vec2 { matrix.values[12] - island.position.x,
                    matrix.values[13] - island.position.y }) * (1.0f / island.scale);
                return Vec3 { flat.x, flat.y,
                    (matrix.values[14] - island.position.z) / island.scale };
            };
            const Vec2 outWorld = normalizeOr(
                Vec2 { placed.values[0], placed.values[1] }, Vec2 { 1.0f, 0.0f });
            const Vec2 out = unturned(outWorld);
            // It leaves the island squarely along X or along Y...
            CHECK(std::abs(std::abs(out.x) + std::abs(out.y) - 1.0f) < 1.0e-3f);
            CHECK(std::min(std::abs(out.x), std::abs(out.y)) < 1.0e-3f);
            const uint32_t side = std::abs(out.x) > 0.5f
                ? (out.x > 0.0f ? 0U : 2U) : (out.y > 0.0f ? 1U : 3U);
            // ...toward the viewer: never off the far side of its island.
            CHECK(outWorld.y >= 0.45f - 1.0e-3f);
            (outWorld.y > 0.99f ? squareOn : aslant) += 1;

            // The pond is the island's last draw, on one of its kind's
            // places, level, as large as the column and turned the same way.
            const BackgroundIslandDraw& pond = field.draws.back();
            CHECK(names[pond.model] == catalog::pond);
            const Vec3 pondAt = inIsland(pond.worldFromModel);
            const catalog::Anchor* column = nullptr;
            for (uint32_t index = 0; index < source.pondCount; ++index) {
                const catalog::Anchor& anchor = source.anchors[source.ponds[index].anchor];
                if (source.ponds[index].side == side &&
                    std::abs(pondAt.x - anchor.x) < 1.0e-3f &&
                    std::abs(pondAt.y - anchor.y) < 1.0e-3f) {
                    column = &anchor;
                }
            }
            CHECK(column != nullptr);
            if (!column) {
                continue;
            }
            CHECK(std::abs(pondAt.z - column->z) < 1.0e-3f);
            const Mat4& pondPlaced = pond.worldFromModel;
            CHECK(std::abs(pondPlaced.values[10] - island.scale * column->half) < 1.0e-4f);
            CHECK(std::abs(pond.scale - island.scale * column->half) < 1.0e-4f);
            const Vec2 pondOut = normalizeOr(
                Vec2 { pondPlaced.values[0], pondPlaced.values[1] }, Vec2 { 1.0f, 0.0f });
            CHECK(std::abs(pondOut.x - outWorld.x) < 1.0e-4f &&
                std::abs(pondOut.y - outWorld.y) < 1.0e-4f);
            CHECK(std::abs(pondPlaced.values[2]) < 1.0e-5f &&
                std::abs(pondPlaced.values[6]) < 1.0e-5f);

            // The fall begins where the pond model's water ends: past the
            // middle of the edge by the model's lip, turned down by as much
            // as the model turns it, and as wide as the gap in the bank.
            const Vec3 lip = inIsland(placed);
            const float reach = column->half * (1.0f + catalog::pondLip);
            CHECK(std::abs(lip.x - (column->x + out.x * reach)) < 2.0e-3f);
            CHECK(std::abs(lip.y - (column->y + out.y * reach)) < 2.0e-3f);
            CHECK(std::abs(lip.z - (column->z +
                column->half * (catalog::pondWater - catalog::pondLipDrop))) < 2.0e-3f);
            CHECK(std::abs(waterfall.width - 2.0f * catalog::pondSpill * column->half) < 1.0e-4f);
            // It falls past the foot of the wall under that side.
            CHECK(waterfall.fall > column->drop[side] + 1.0f);
            CHECK(waterfall.fall < column->drop[side] + 5.0f);

            if (island.farCopy) {
                // The one merged model, and the pond.
                CHECK(field.draws.size() == 2);
                continue;
            }
            // Body, rocks, trees, pond: no tree stands on the pond's column,
            // or so near it that it would hang over the water.
            CHECK(field.draws.size() > 3);
            for (std::size_t index = 2; index + 1 < field.draws.size(); ++index) {
                CHECK(names[field.draws[index].model] != catalog::pond);
                const Vec3 foot = inIsland(field.draws[index].worldFromModel);
                CHECK(std::max(std::abs(foot.x - column->x), std::abs(foot.y - column->y)) -
                    column->half >= catalog::pondClear - 1.0e-3f);
            }
        }
    }
    CHECK(falls == catalog::islands.size() * 40U);
    // Both the sides that face the viewer squarely and those aslant are used.
    CHECK(squareOn > falls / 4);
    CHECK(aslant > 0);
}

// What the game assumes of the kit's ponds: every kind of island has places
// for one, each a column two cells wide with a high wall under the side the
// pond empties over, and the pond model's gap and lip are of a size a
// column's top can hold.
void testTheKitsPondPlacesCanHoldAPond()
{
    namespace catalog = backgroundIslandCatalog;
    for (const catalog::Island& island : catalog::islands) {
        CHECK(island.pondCount >= 3);
        std::set<uint32_t> sidesSeen;
        for (uint32_t index = 0; index < island.pondCount; ++index) {
            const catalog::Pond& pond = island.ponds[index];
            CHECK(pond.anchor < island.anchorCount);
            CHECK(pond.side < 4);
            if (pond.anchor >= island.anchorCount || pond.side >= 4) {
                continue;
            }
            const catalog::Anchor& anchor = island.anchors[pond.anchor];
            CHECK(std::abs(anchor.half - island.cell) < 1.0e-3f);
            CHECK(anchor.drop[pond.side] >= 3.0f);
            sidesSeen.insert(pond.side);
        }
        // A pond can be seen from most of the way round an island.
        CHECK(sidesSeen.size() >= 3);
        // Each column has a number of its own for its tree to be drawn by.
        std::set<uint32_t> numbers;
        for (uint32_t index = 0; index < island.anchorCount; ++index) {
            numbers.insert(island.anchors[index].tree);
        }
        CHECK(numbers.size() == island.anchorCount);
    }
    CHECK(catalog::pondWater > 0.0f && catalog::pondWater < 0.3f);
    CHECK(catalog::pondSpill > 0.1f && catalog::pondSpill < 0.5f);
    CHECK(catalog::pondLip > 0.0f && catalog::pondLip < 0.2f);
    CHECK(catalog::pondLipDrop > catalog::pondWater);
    CHECK(catalog::pondClear > 0.0f && catalog::pondClear < 2.0f);
}

// Whether an island has a waterfall, and where, is the island's own: the
// share sets how many have one, the time and the camera's place change
// nothing, and a viewer on the other side sees the fall on that side.
void testTheShareOfIslandsWithAWaterfallIsTheSettings()
{
    const Vec2 target { 3.0f, 2.0f };
    const BackgroundIslandView view = viewOver(target);
    constexpr uint32_t islands = 400;
    const auto fallOf = [&](uint32_t key, float share, const BackgroundIslandView& from,
                            float seconds) {
        BackgroundIsland island = bakedUnder(target, -40.0f, key * 2654435761U + 17U);
        island.kind = static_cast<uint8_t>(key % 3U);
        island.yawDegrees = static_cast<float>(key % 360U);
        BackgroundIslandSettings settings = still();
        settings.waterfallShare = share;
        BackgroundIslandField field;
        expandBackgroundIslands(std::span { &island, 1 }, from, seconds, settings, field);
        CHECK(field.waterfalls.size() <= 1);
        return field;
    };
    // bakedUnder stands the island 19 tiles toward -Y of the target: the
    // same view, mirrored across it, and one from straight above it.
    BackgroundIslandView behind = view;
    behind.eye.y = 2.0f * (target.y - 19.0f) - view.eye.y;
    for (Vec3& ray : behind.cornerRays) {
        ray.y = -ray.y;
    }
    BackgroundIslandView above;
    above.eye = { target.x, target.y - 19.0f, 14.0f };
    const std::array<Vec2, 4> corners { Vec2 { -0.5f, -0.5f }, Vec2 { 0.5f, -0.5f },
        Vec2 { 0.5f, 0.5f }, Vec2 { -0.5f, 0.5f } };
    for (std::size_t index = 0; index < corners.size(); ++index) {
        above.cornerRays[index] = normalizeOr(
            Vec3 { corners[index].x, corners[index].y, -1.0f }, Vec3 { 0.0f, 0.0f, -1.0f });
    }
    std::size_t few = 0, many = 0, all = 0, fromBehind = 0, fromAbove = 0;
    for (uint32_t key = 0; key < islands; ++key) {
        CHECK(fallOf(key, 0.0f, view, 0.0f).waterfalls.empty());
        const BackgroundIslandField some = fallOf(key, 0.4f, view, 0.0f);
        const BackgroundIslandField most = fallOf(key, 0.8f, view, 0.0f);
        few += some.waterfalls.size();
        many += most.waterfalls.size();
        all += fallOf(key, 1.0f, view, 0.0f).waterfalls.size();
        // From straight above every place is in view: the share alone decides.
        fromAbove += fallOf(key, 0.4f, above, 0.0f).waterfalls.size();
        if (some.waterfalls.empty()) {
            continue;
        }
        // A larger share adds falls and moves none.
        CHECK(sameField(some, most));
        // Neither does the clock, nor the camera's place.
        CHECK(sameField(some, fallOf(key, 0.4f, view, 31.0f)));
        CHECK(sameField(some, fallOf(key, 0.4f, viewOver(target + Vec2 { 2.0f, -1.5f }), 0.0f)));
        CHECK(some.waterfalls.front().worldFromFall.values[1] > 0.0f);
        // Seen from the other side, the fall is on the other side, if the
        // island has a place for a pond there.
        const BackgroundIslandField turned = fallOf(key, 0.4f, behind, 0.0f);
        if (turned.waterfalls.size() == 1) {
            ++fromBehind;
            CHECK(turned.waterfalls.front().worldFromFall.values[1] < 0.0f);
        }
    }
    // Not every island has a place that looks the viewer's way at every
    // turn, so a little under the share have a fall; most do.
    CHECK(all > islands * 8U / 10U && all <= islands);
    CHECK(fromAbove > islands * 3U / 10U && fromAbove < islands / 2U);
    CHECK(few > fromAbove * 8U / 10U && few <= fromAbove);
    CHECK(many > few * 3U / 2U);
    CHECK(fromBehind > few * 6U / 10U);
}

// In the world grid two islands of a layer cannot touch, however the seed
// falls: each keeps to the middle of its cell by its own width.
void testWorldGridNeighboursDoNotTouch()
{
    namespace catalog = backgroundIslandCatalog;
    std::size_t pairs = 0;
    for (uint32_t seed = 1; seed <= 40; ++seed) {
        BackgroundIslandSettings bare = still();
        bare.treeShare = 0.0f;
        BackgroundIslandField field;
        placeBackgroundIslands(seed, viewOver({ static_cast<float>(seed) * 13.0f, 4.0f }), 0.0f, bare, field);
        // One sphere an island, taken from its first draw.
        std::vector<Vec4> spheres;
        for (const BackgroundIslandDraw& draw : field.draws) {
            if (spheres.empty() || !(spheres.back() == draw.sphere)) {
                spheres.push_back(draw.sphere);
            }
        }
        for (std::size_t a = 0; a < spheres.size(); ++a) {
            for (std::size_t b = a + 1; b < spheres.size(); ++b) {
                const bool sameLayer =
                    (spheres[a].z > -54.0f) == (spheres[b].z > -54.0f);
                if (!sameLayer) {
                    continue;
                }
                ++pairs;
                const float dx = spheres[a].x - spheres[b].x;
                const float dy = spheres[a].y - spheres[b].y;
                CHECK(std::sqrt(dx * dx + dy * dy) >= spheres[a].w + spheres[b].w);
            }
        }
    }
    CHECK(pairs > 100);
    CHECK(backgroundIslandLayers[0].bottom > -54.0f && backgroundIslandLayers[1].top < -54.0f);
    (void)catalog::islands;
}

std::string textOf(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    std::stringstream text;
    text << input.rdbuf();
    return text.str();
}

std::string lowered(std::string_view text)
{
    std::string result;
    for (const char letter : text) {
        if (letter != '_') {
            const int lower = std::tolower(static_cast<unsigned char>(letter));
            result.push_back(static_cast<char>(lower));
        }
    }
    return result;
}

// The script that builds the models marks each face with what it is made
// of, as a number; the shader draws each material's grain by that number.
// Neither includes the other: this reads both as text.
void testTheShaderAndTheKitNameTheSameMaterials()
{
    std::map<std::string, int> drawn;
    {
        std::istringstream lines(textOf(std::filesystem::path { SOKOBAN_TEST_SHADER_INCLUDE_DIR }
            / "BackgroundIslandSurface.glsl"));
        constexpr std::string_view opening = "const int backgroundIsland";
        for (std::string line; std::getline(lines, line);) {
            if (!line.starts_with(opening)) {
                continue;
            }
            const std::size_t equals = line.find('=');
            CHECK(equals != std::string::npos);
            if (equals == std::string::npos) {
                continue;
            }
            const std::size_t end = line.find(' ', opening.size());
            const std::string name
                = lowered(line.substr(opening.size(), end - opening.size()));
            drawn[name] = std::stoi(line.substr(equals + 1));
        }
    }
    std::map<std::string, int> built;
    {
        std::istringstream lines(textOf(std::filesystem::path { SOKOBAN_TEST_TOOLS_DIR }
            / "make_background_islands.py"));
        for (std::string line; std::getline(lines, line);) {
            if (!line.starts_with("KIND_")) {
                continue;
            }
            const std::size_t equals = line.find('=');
            CHECK(equals != std::string::npos);
            if (equals == std::string::npos) {
                continue;
            }
            std::istringstream names(line.substr(0, equals));
            std::istringstream numbers(line.substr(equals + 1));
            std::string name, number;
            while (std::getline(names, name, ',') && std::getline(numbers, number, ',')) {
                name.erase(0, name.find_first_not_of(' '));
                name.erase(name.find_last_not_of(' ') + 1);
                CHECK(name.starts_with("KIND_"));
                built[lowered(name.substr(5))] = std::stoi(number);
            }
        }
    }
    CHECK(drawn.size() == 9);
    CHECK(drawn == built);
    // A kind travels as itself over eight, in a channel that holds 0 to 1,
    // and the shader lights the eighth as foliage.
    std::set<int> numbers;
    for (const auto& [name, number] : drawn) {
        CHECK(number >= 0 && number <= 8);
        numbers.insert(number);
    }
    CHECK(numbers.size() == drawn.size());
    CHECK(drawn.contains("rock") && drawn["rock"] == 0);
    CHECK(drawn.contains("leaf") && drawn["leaf"] == 8);
}

// The draw makes six vertices for each particle and the shader takes each
// six for one: the two have to agree on how many particles there are.
// Neither includes the other, so this reads the shader's as text.
void testTheDrawAndTheShaderAgreeOnAWaterfallsParticles()
{
    std::map<std::string, int> numbers;
    std::istringstream lines(textOf(std::filesystem::path { SOKOBAN_TEST_SHADER_INCLUDE_DIR }
        / "BackgroundIslandWaterfall.glsl"));
    constexpr std::string_view opening = "const int backgroundIslandWaterfall";
    for (std::string line; std::getline(lines, line);) {
        if (!line.starts_with(opening)) {
            continue;
        }
        const std::size_t equals = line.find('=');
        CHECK(equals != std::string::npos);
        if (equals == std::string::npos) {
            continue;
        }
        const std::size_t end = line.find(' ', opening.size());
        numbers[line.substr(opening.size(), end - opening.size())] =
            std::stoi(line.substr(equals + 1));
    }
    CHECK(numbers.size() == 3);
    CHECK(numbers["Particles"] == static_cast<int>(backgroundIslandWaterfallParticles));
    // The sheet, then streaks and drops, and what is left is mist: there
    // has to be some.
    CHECK(numbers["Streaks"] > 0 && numbers["Drops"] > 0);
    CHECK(1 + numbers["Streaks"] + numbers["Drops"] < numbers["Particles"]);
}

void testTheCatalogueNamesEveryModelOnce()
{
    const auto& names = backgroundIslandModelNames();
    std::set<std::string_view> unique(names.begin(), names.end());
    CHECK(unique.size() == names.size());
    for (const auto& island : backgroundIslandCatalog::islands) {
        CHECK(island.anchorCount > 0);
        CHECK(island.radius > 0.0f && island.cell > 0.0f);
    }
}

// A biome is a prefix before the kit's names and sixteen models under them.
void testEveryBiomeHasItsModels()
{
    const AssetManifest manifest = AssetManifest::loadFromFile(
        std::filesystem::path { SOKOBAN_TEST_ASSET_DIR } / "manifest.json");
    const auto& kit = backgroundIslandModelNames();
    std::set<std::string_view> unique;
    std::set<std::string_view> biomes;
    for (std::size_t index = 0; index < islandBiomeNames.size(); ++index) {
        const auto [biome, name] = islandBiomeNames[index];
        // The names stand in the order of the biomes, and lead back to them.
        CHECK(static_cast<std::size_t>(biome) == index);
        CHECK(islandBiomeName(biome) == name);
        CHECK(islandBiomeFromName(name) == biome);
        biomes.insert(name);
        const auto& names = backgroundIslandModelNames(biome);
        const BackgroundIslandModels models = resolveBackgroundIslandModels(manifest, biome);
        for (std::size_t model = 0; model < names.size(); ++model) {
            CHECK(names[model].ends_with(kit[model]));
            CHECK(!models[model].isCube());
            unique.insert(names[model]);
        }
    }
    CHECK(biomes.size() == islandBiomeNames.size());
    CHECK(unique.size() == islandBiomeNames.size() * kit.size());
    CHECK(!islandBiomeFromName("Snow"));
    CHECK(!islandBiomeFromName(""));
}

// Whatever its biome is, a level's islands stand where they stood, with a
// plant wherever there was one and a pond wherever there was one. What
// falls out of the pond is the biome's: water, lava, or nothing.
void testABiomeMovesNoIslandAndPoursWhatItsPondsHold()
{
    const auto& names = backgroundIslandModelNames();
    const auto isTree = [&](const BackgroundIslandDraw& draw) {
        return names[draw.model].starts_with("BackgroundTree");
    };
    const auto isSmall = [&](const BackgroundIslandDraw& draw) {
        return names[draw.model].ends_with("Tree05") || names[draw.model].ends_with("Tree06");
    };
    const std::set<IslandBiome> dry {
        IslandBiome::Snow, IslandBiome::Frozen, IslandBiome::Desert, IslandBiome::Canyon };
    for (const auto& [biome, name] : islandBiomeNames) {
        std::map<std::string_view, int> plants;
        std::size_t falls = 0;
        std::size_t woodlandFalls = 0;
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            BackgroundIslandSettings settings = still();
            settings.waterfallShare = 1.0f;
            BackgroundIslandField woodland;
            placeBackgroundIslands(seed, viewOver({ 0.0f, 0.0f }), 0.0f, settings, woodland);
            settings.biome = biome;
            BackgroundIslandField field;
            placeBackgroundIslands(seed, viewOver({ 0.0f, 0.0f }), 0.0f, settings, field);
            CHECK(field.islandCount == woodland.islandCount);
            CHECK(field.draws.size() == woodland.draws.size());
            for (std::size_t index = 0;
                 index < std::min(field.draws.size(), woodland.draws.size()); ++index) {
                const BackgroundIslandDraw& draw = field.draws[index];
                CHECK(isTree(draw) == isTree(woodland.draws[index]));
                CHECK(isTree(draw) || draw.model == woodland.draws[index].model);
                CHECK(isTree(draw) || draw.worldFromModel == woodland.draws[index].worldFromModel);
                if (isTree(draw)) {
                    ++plants[names[draw.model]];
                }
                CHECK(biome != IslandBiome::Woodland || !isSmall(draw));
            }
            falls += field.waterfalls.size();
            woodlandFalls += woodland.waterfalls.size();
        }
        CHECK(woodlandFalls > 0);
        CHECK(falls == (dry.contains(biome) ? 0U : woodlandFalls));
        CHECK((backgroundIslandLiquid(biome) == BackgroundIslandLiquid::None) == dry.contains(biome));
        // All six kinds of a biome's plants grow; woodland's golden trees
        // wait for a golden column, and the kit has none.
        CHECK(plants.size() == (biome == IslandBiome::Woodland ? 4U : 6U));
    }
}

// The draw tells the waterfall's shader what falls by a number.
void testTheShaderKnowsEveryLiquidByItsNumber()
{
    std::map<std::string, int> numbers;
    std::istringstream lines(textOf(std::filesystem::path { SOKOBAN_TEST_SHADER_INCLUDE_DIR }
        / "BackgroundIslandWaterfall.glsl"));
    constexpr std::string_view opening = "const int backgroundIslandLiquid";
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with(opening)) {
            const std::size_t end = line.find(' ', opening.size());
            numbers[line.substr(opening.size(), end - opening.size())] =
                std::stoi(line.substr(line.find('=') + 1));
        }
    }
    const std::map<std::string, int> liquids {
        { "Water", static_cast<int>(BackgroundIslandLiquid::Water) },
        { "Lava", static_cast<int>(BackgroundIslandLiquid::Lava) },
        { "BogWater", static_cast<int>(BackgroundIslandLiquid::BogWater) },
        { "JungleWater", static_cast<int>(BackgroundIslandLiquid::JungleWater) },
    };
    CHECK(numbers == liquids);
}

} // namespace

int main()
{
    testTheSameSeedAndViewGiveTheSameField();
    testEveryIslandLiesInItsLayerBelowTheBoard();
    testAnIslandKeepsItsPlaceWhileTheCameraMoves();
    testTheSettingsSwitchIslandsAndTreesOff();
    testBakedIslandsAreDrawnWhereTheyWereBaked();
    testEveryTreeStandsBesideAnEdgeOfItsColumn();
    testAWaterfallPoursFromAPondTheViewerSees();
    testTheKitsPondPlacesCanHoldAPond();
    testTheShareOfIslandsWithAWaterfallIsTheSettings();
    testWorldGridNeighboursDoNotTouch();
    testTheShaderAndTheKitNameTheSameMaterials();
    testTheDrawAndTheShaderAgreeOnAWaterfallsParticles();
    testTheCatalogueNamesEveryModelOnce();
    testEveryBiomeHasItsModels();
    testABiomeMovesNoIslandAndPoursWhatItsPondsHold();
    testTheShaderKnowsEveryLiquidByItsNumber();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "background_islands: " << checks << " checks passed\n";
    return 0;
}
