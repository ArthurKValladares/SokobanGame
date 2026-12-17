// The islands that float below the board as scenery: that a seed and a view
// always give the same field, that seeds differ, that an island keeps its
// place while the camera moves, that every island lies in its layer and well
// below the board, and that the settings switch islands and trees off.
//
// The settings are this file's own, so retuning BackgroundIslandsConfig.hpp
// does not move it.

#include "TestHarness.hpp"

#include "engine/render/BackgroundIslandCatalog.hpp"
#include "engine/render/BackgroundIslands.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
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

BackgroundIslandSettings still()
{
    return { .density = 1.0f, .farDensity = 1.0f, .treeShare = 0.5f, .bob = 0.0f };
}

Vec3 placeOf(const BackgroundIslandDraw& draw)
{
    return { draw.worldFromModel.values[12], draw.worldFromModel.values[13],
        draw.worldFromModel.values[14] };
}

bool sameField(const BackgroundIslandField& a, const BackgroundIslandField& b)
{
    if (a.draws.size() != b.draws.size() || a.mistSphereCount != b.mistSphereCount) {
        return false;
    }
    for (std::size_t index = 0; index < a.draws.size(); ++index) {
        if (a.draws[index].model != b.draws[index].model ||
            !(a.draws[index].worldFromModel == b.draws[index].worldFromModel)) {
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

} // namespace

int main()
{
    testTheSameSeedAndViewGiveTheSameField();
    testEveryIslandLiesInItsLayerBelowTheBoard();
    testAnIslandKeepsItsPlaceWhileTheCameraMoves();
    testTheSettingsSwitchIslandsAndTreesOff();
    testTheCatalogueNamesEveryModelOnce();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "background_islands: " << checks << " checks passed\n";
    return 0;
}
