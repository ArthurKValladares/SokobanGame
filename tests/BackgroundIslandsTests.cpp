// The islands that float below the board as scenery: that a seed and a view
// always give the same field, that seeds differ, that an island keeps its
// place while the camera moves, that every island lies in its layer and well
// below the board, and that the settings switch islands and trees off; that
// a level's baked islands are drawn where they were baked; that every tree
// stands where its roots lie on the stone; that two islands of the world
// grid cannot touch; and that the shader and the script that builds the
// models give the materials the same numbers.
//
// The settings are this file's own, so retuning BackgroundIslandsConfig.hpp
// does not move it.

#include "TestHarness.hpp"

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
    CHECK(drawn.size() == 6);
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
    testBakedIslandsAreDrawnWhereTheyWereBaked();
    testEveryTreeStandsBesideAnEdgeOfItsColumn();
    testWorldGridNeighboursDoNotTouch();
    testTheShaderAndTheKitNameTheSameMaterials();
    testTheCatalogueNamesEveryModelOnce();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "background_islands: " << checks << " checks passed\n";
    return 0;
}
