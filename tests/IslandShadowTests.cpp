// The island's shadow on the sea of cloud: which tiles cast it, where it
// falls for a sun overhead and a sun aslant, how soft its edge is, how the
// drop moves it, and that the grid behind it holds still under a pan and
// grows its nodes for a view too wide for it.
//
// The lighting is this file's own, so retuning IslandShadowConfig.hpp does
// not move it.

#include "TestHarness.hpp"

#include "engine/render/IslandShadow.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <regex>
#include <string>

namespace {

using namespace sokoban;

bool near(float actual, float expected, float tolerance = 1.0e-4f)
{
    return std::abs(actual - expected) <= tolerance;
}

// A frame seen in 3D over a sky, with a shadow two tiles soft drawn on
// height zero, and the sun straight overhead.
RenderFrameData frame()
{
    RenderFrameData result;
    result.viewMode = RenderViewMode::Isometric3D;
    result.skyCloudsEnabled = true;
    result.lighting.sun.direction = { 0.0f, 0.0f, 1.0f };
    result.lighting.islandShadow = {
        .enabled = true,
        .strength = 0.6f,
        .below = 0.25f,
        .drop = 0.0f,
        .softness = 2.0f,
    };
    return result;
}

// A sun that puts the top of a pole one tile high `x` and `y` tiles from
// its foot.
void slant(RenderFrameData& target, float x, float y)
{
    target.lighting.sun.direction = { -x, -y, 1.0f };
}

RenderFrameData::Tile& tile(
    RenderFrameData& target, float x, float y, float base, float height)
{
    target.tiles.push_back({
        .position = { x, y },
        .baseElevation = base,
        .height = height,
    });
    return target.tiles.back();
}

// A slab one tile thick whose top is height zero.
void slab(RenderFrameData& target, int left, int top, int width, int height)
{
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            tile(target, static_cast<float>(left + x),
                static_cast<float>(top + y), -1.0f, 1.0f);
        }
    }
}

constexpr IslandShadowView around { { -4.0f, -4.0f }, { 20.0f, 14.0f } };

std::optional<int> glslInt(const std::string& text, const std::string& pattern)
{
    std::smatch match;
    if (!std::regex_search(text, match, std::regex(pattern))) {
        return std::nullopt;
    }
    return std::stoi(match[1].str());
}

void testNoShadowWithoutAnIslandASkyOrALight()
{
    TEST("noShadowWithoutAnIslandASkyOrALight");
    RenderFrameData lit = frame();
    slab(lit, 0, 0, 12, 8);
    CHECK(islandShadowLanes(lit, around) != IslandShadowLanes {});

    RenderFrameData off = lit;
    off.lighting.islandShadow.enabled = false;
    CHECK(islandShadowLanes(off, around) == IslandShadowLanes {});

    RenderFrameData faint = lit;
    faint.lighting.islandShadow.strength = 0.0f;
    CHECK(islandShadowLanes(faint, around) == IslandShadowLanes {});

    RenderFrameData noSky = lit;
    noSky.skyCloudsEnabled = false;
    CHECK(islandShadowLanes(noSky, around) == IslandShadowLanes {});

    RenderFrameData flat = lit;
    flat.viewMode = RenderViewMode::TopDown2D;
    CHECK(islandShadowLanes(flat, around) == IslandShadowLanes {});

    // A view that sees nothing, and one that sees no island.
    CHECK(islandShadowLanes(lit, { { 3.0f, 3.0f }, { 3.0f, 9.0f } }) ==
        IslandShadowLanes {});
    CHECK(islandShadowLanes(lit, { { 60.0f, 60.0f }, { 80.0f, 70.0f } }) ==
        IslandShadowLanes {});
    CHECK(islandShadowLanes(frame(), around) == IslandShadowLanes {});

    // What casts no shadow on the board casts none on the clouds: a
    // preview, a pick volume, a gate's energy. Nor does what is not the
    // island: a rock or a hero, which have a life of their own, and a
    // decoration, whose box is not its mesh's.
    RenderFrameData ghosts = frame();
    tile(ghosts, 2.0f, 2.0f, 0.0f, 1.0f).isEditorPreview = true;
    tile(ghosts, 3.0f, 2.0f, 0.0f, 1.0f).isResizePreview = true;
    tile(ghosts, 4.0f, 2.0f, 0.0f, 1.0f).pickOnly = true;
    tile(ghosts, 5.0f, 2.0f, 0.0f, 1.0f).effect =
        RenderSurfaceEffect::GateEnergy;
    tile(ghosts, 6.0f, 2.0f, 0.0f, 1.0f).modelTransform =
        RenderFrameData::ModelTransform {};
    tile(ghosts, 7.0f, 2.0f, 0.0f, 1.0f).renderableId = 41;
    tile(ghosts, 8.0f, 2.0f, 0.0f, 1.0f).animationInstanceId = 7;
    CHECK(islandShadowLanes(ghosts, around) == IslandShadowLanes {});
}

void testTheShadowIsTheIslandsShapeWithASoftEdge()
{
    TEST("theShadowIsTheIslandsShapeWithASoftEdge");
    RenderFrameData lit = frame();
    slab(lit, 0, 0, 12, 8);
    const IslandShadowLanes lanes = islandShadowLanes(lit, around);

    // What the sky is told besides the grid.
    CHECK(near(lanes.area.w, 0.6f));
    CHECK(near(lanes.area.z, 1.0f));
    CHECK(near(lanes.plane.x, 0.0f) && near(lanes.plane.y, 0.0f));
    CHECK(near(lanes.plane.z, 0.0f));
    CHECK(near(lanes.plane.w, 0.25f));

    // Whole well inside, half on the outline, gone the soft edge's width
    // outside it. A node is a tile across and holds a byte, and the sky
    // reads three of them a side, so "on the outline" is a little soft.
    CHECK(near(islandShadowCover(lanes, { 6.0f, 4.0f }), 1.0f, 0.02f));
    CHECK(near(islandShadowCover(lanes, { 0.0f, 4.0f }), 0.5f, 0.04f));
    CHECK(near(islandShadowCover(lanes, { 12.0f, 4.0f }), 0.5f, 0.04f));
    CHECK(near(islandShadowCover(lanes, { 6.0f, 0.0f }), 0.5f, 0.04f));
    CHECK(near(islandShadowCover(lanes, { 6.0f, 8.0f }), 0.5f, 0.04f));
    CHECK(islandShadowCover(lanes, { -2.6f, 4.0f }) < 0.02f);
    CHECK(islandShadowCover(lanes, { 6.0f, 10.6f }) < 0.02f);
    CHECK(islandShadowCover(lanes, { 2.6f, 4.0f }) > 0.98f);
    // A corner has a quarter of the island around it.
    CHECK(near(islandShadowCover(lanes, { 0.0f, 0.0f }), 0.25f, 0.04f));
    // Far from the grid there is no island.
    CHECK(islandShadowCover(lanes, { 500.0f, -500.0f }) == 0.0f);

    // Across the edge it only ever falls, and by no step: the reading has
    // no crease where the nearest node changes.
    float last = islandShadowCover(lanes, { 6.0f, 4.0f });
    for (int step = 1; step <= 400; ++step) {
        const float at = 6.0f + static_cast<float>(step) * 0.025f;
        const float cover = islandShadowCover(lanes, { at, 4.0f });
        CHECK(cover <= last + 1.0e-4f);
        CHECK(last - cover < 0.02f);
        last = cover;
    }
    CHECK(last == 0.0f);

    // A softer edge reaches further out and bites further in.
    RenderFrameData soft = lit;
    soft.lighting.islandShadow.softness = 4.0f;
    const IslandShadowLanes softer = islandShadowLanes(soft, around);
    CHECK(islandShadowCover(softer, { -2.0f, 4.0f }) >
        islandShadowCover(lanes, { -2.0f, 4.0f }) + 0.05f);
    CHECK(islandShadowCover(softer, { 2.0f, 4.0f }) <
        islandShadowCover(lanes, { 2.0f, 4.0f }) - 0.05f);

    // A hole in the island is a hole in its shadow.
    RenderFrameData ring = frame();
    ring.lighting.islandShadow.softness = 0.5f;
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 9; ++x) {
            if (x < 3 || x > 5 || y < 3 || y > 5) {
                tile(ring, static_cast<float>(x), static_cast<float>(y),
                    -1.0f, 1.0f);
            }
        }
    }
    const IslandShadowLanes holed = islandShadowLanes(ring, around);
    CHECK(islandShadowCover(holed, { 4.5f, 4.5f }) < 0.05f);
    CHECK(islandShadowCover(holed, { 1.5f, 4.5f }) > 0.9f);
}

void testASlantingSunCastsATilesTopFurtherThanItsFoot()
{
    TEST("aSlantingSunCastsATilesTopFurtherThanItsFoot");
    // A sun that moves a shadow two tiles along x for each tile of height.
    RenderFrameData lit = frame();
    slant(lit, 2.0f, 0.0f);
    lit.lighting.islandShadow.softness = 0.5f;
    // A wall three tiles high on the ground, four tiles long.
    for (int y = 0; y < 4; ++y) {
        tile(lit, 0.0f, static_cast<float>(y), 0.0f, 3.0f);
    }
    const IslandShadowLanes lanes = islandShadowLanes(lit, around);
    CHECK(near(lanes.plane.x, 2.0f) && near(lanes.plane.y, 0.0f));
    // Its rays come down from its foot, at x 0 to 1, to its top's, at x 6
    // to 7, and nowhere up-sun of it or beside it.
    CHECK(islandShadowCover(lanes, { 1.5f, 2.0f }) > 0.98f);
    CHECK(islandShadowCover(lanes, { 3.5f, 2.0f }) > 0.98f);
    CHECK(islandShadowCover(lanes, { 5.5f, 2.0f }) > 0.98f);
    CHECK(near(islandShadowCover(lanes, { 0.0f, 2.0f }), 0.5f, 0.02f));
    CHECK(near(islandShadowCover(lanes, { 7.0f, 2.0f }), 0.5f, 0.02f));
    CHECK(islandShadowCover(lanes, { 9.0f, 2.0f }) < 0.02f);
    CHECK(islandShadowCover(lanes, { -2.0f, 2.0f }) < 0.02f);
    CHECK(islandShadowCover(lanes, { 3.5f, 6.5f }) < 0.02f);

    // A slab in the air casts from where it is and not from the ground
    // under it: at height 4 to 5, eight to ten tiles down-sun.
    RenderFrameData raised = frame();
    slant(raised, 2.0f, 0.0f);
    raised.lighting.islandShadow.softness = 0.5f;
    for (int y = 0; y < 4; ++y) {
        tile(raised, 0.0f, static_cast<float>(y), 4.0f, 1.0f);
    }
    const IslandShadowLanes floating = islandShadowLanes(raised, around);
    CHECK(islandShadowCover(floating, { 0.5f, 2.0f }) < 0.02f);
    CHECK(islandShadowCover(floating, { 9.5f, 2.0f }) > 0.98f);

    // The sun's slope is the cloud light's, and so is its floor: a sun on
    // the horizon does not throw the shadow to the end of the world.
    RenderFrameData low = frame();
    low.lighting.sun.direction = { -1.0f, 0.0f, 0.01f };
    slab(low, 0, 0, 12, 8);
    const Vec2 slope = cloudLightProjection(low.lighting);
    const IslandShadowLanes lowLanes = islandShadowLanes(low, around);
    CHECK(near(lowLanes.plane.x, slope.x) && near(lowLanes.plane.y, slope.y));
    CHECK(slope.x < 5.5f);
}

void testTheDropSlidesTheShadowDownSun()
{
    TEST("theDropSlidesTheShadowDownSun");
    RenderFrameData lit = frame();
    slant(lit, 1.0f, 0.5f);
    lit.lighting.islandShadow.drop = 4.0f;
    slab(lit, 0, 0, 12, 8);
    CHECK(near(islandShadowPlaneHeight(lit.lighting), -4.0f));
    const IslandShadowLanes lanes = islandShadowLanes(lit, around);
    CHECK(near(lanes.plane.z, -4.0f));

    // Looking straight down, the shadow of the island's middle is seen
    // four tiles' worth of slope down-sun of it, and the island's own
    // middle shows the cloud its up-sun edge shades.
    const Vec3 down { 0.0f, 0.0f, -1.0f };
    CHECK(islandShadowAlongRay(lanes, { 10.0f, 6.0f, 30.0f }, down) > 0.98f);
    CHECK(near(islandShadowAlongRay(lanes, { 10.0f, 6.0f, 30.0f }, down),
        islandShadowCover(lanes, { 6.0f, 4.0f })));
    CHECK(near(islandShadowAlongRay(lanes, { 4.0f, 6.0f, 30.0f }, down),
        islandShadowCover(lanes, { 0.0f, 4.0f })));
    CHECK(islandShadowAlongRay(lanes, { -1.0f, 1.0f, 30.0f }, down) < 0.02f);

    // A ray aslant is asked where it meets the plane, four tiles down.
    const Vec3 aslant { 0.5f, 0.0f, -1.0f };
    CHECK(near(islandShadowAlongRay(lanes, { 0.0f, 6.0f, 6.0f }, aslant),
        islandShadowCover(lanes, { 5.0f - 4.0f, 6.0f - 2.0f })));

    // No shadow for a ray that never comes down to the plane, or an eye
    // under it.
    CHECK(islandShadowAlongRay(lanes, { 6.0f, 4.0f, 30.0f },
        { 1.0f, 0.0f, 0.0f }) == 0.0f);
    CHECK(islandShadowAlongRay(lanes, { 6.0f, 4.0f, 30.0f },
        { 0.0f, 0.0f, 1.0f }) == 0.0f);
    CHECK(islandShadowAlongRay(lanes, { 10.0f, 6.0f, -5.0f }, down) == 0.0f);

    // A negative drop is none.
    lit.lighting.islandShadow.drop = -3.0f;
    CHECK(islandShadowPlaneHeight(lit.lighting) == 0.0f);
}

void testTheGridHoldsStillUnderAPanAndGrowsForAWideView()
{
    TEST("theGridHoldsStillUnderAPanAndGrowsForAWideView");
    // An island far larger than any view of it, with a ragged shore.
    RenderFrameData lit = frame();
    slant(lit, 0.7f, 1.1f);
    lit.lighting.islandShadow.drop = 2.5f;
    for (int y = -30; y < 40; ++y) {
        for (int x = -30; x < 50; ++x) {
            // Its shore runs through what the views below see.
            if ((x * 7 + y * 13) % 11 != 0 && x + y < 26) {
                tile(lit, static_cast<float>(x), static_cast<float>(y),
                    -1.0f, (x + y) % 5 == 0 ? 3.0f : 1.0f);
            }
        }
    }
    // The view pans by amounts that are no whole number of nodes. What
    // both views see reads the same from either grid.
    const IslandShadowView first { { 2.0f, 1.0f }, { 22.0f, 13.0f } };
    const IslandShadowView second { { 5.3f, 2.7f }, { 25.3f, 14.7f } };
    const IslandShadowLanes one = islandShadowLanes(lit, first);
    const IslandShadowLanes two = islandShadowLanes(lit, second);
    CHECK(near(one.area.z, 1.0f) && near(two.area.z, 1.0f));
    CHECK(one.area.x != two.area.x);
    const Vec2 slope = cloudLightProjection(lit.lighting);
    bool varied = false;
    for (float y = 3.0f; y <= 12.5f; y += 0.37f) {
        for (float x = 5.5f; x <= 21.5f; x += 0.41f) {
            // The place the sky asks about for this point of the plane.
            const Vec2 place { x - 2.5f * slope.x, y - 2.5f * slope.y };
            const float cover = islandShadowCover(one, place);
            CHECK(near(cover, islandShadowCover(two, place), 1.0e-6f));
            varied = varied || (cover > 0.1f && cover < 0.9f);
        }
    }
    CHECK(varied);

    // A view wider than the grid has nodes for is given larger nodes,
    // still on a lattice of their own size.
    const IslandShadowLanes wide =
        islandShadowLanes(lit, { { -20.0f, -10.0f }, { 40.0f, 30.0f } });
    CHECK(near(wide.area.z, 0.5f));
    CHECK(near(std::fmod(std::abs(wide.area.x), 2.0f), 0.0f));
    CHECK(near(std::fmod(std::abs(wide.area.y), 2.0f), 0.0f));
    CHECK(islandShadowCover(wide, { 2.0f, 2.0f }) > 0.8f);
    // And the grid still reaches everything the view can ask about.
    const float nodes = static_cast<float>(islandShadowGridWidth);
    CHECK(wide.area.x <= -20.0f - 2.5f * slope.x - 2.0f);
    CHECK(wide.area.x + nodes * 2.0f >= 40.0f - 2.5f * slope.x + 2.0f);

    // A view of half the world has no island shadow worth the name.
    CHECK(islandShadowLanes(lit, { { -4000.0f, -4000.0f },
        { 4000.0f, 4000.0f } }) == IslandShadowLanes {});

    // The work is done for every view of every frame; say what it costs
    // on a board of this size, about five thousand tiles.
    const auto start = std::chrono::steady_clock::now();
    uint32_t held = 0;
    for (int run = 0; run < 50; ++run) {
        held += islandShadowLanes(lit, first).grid[100];
    }
    const double microseconds = std::chrono::duration<double, std::micro>(
        std::chrono::steady_clock::now() - start).count() / 50.0;
    std::cout << "  islandShadowLanes over " << lit.tiles.size()
              << " tiles: " << microseconds << " us (" << held % 7U << ")\n";
}

void testAViewIsWhatItSeesOfThePlaneNearTheBoard()
{
    TEST("aViewIsWhatItSeesOfThePlaneNearTheBoard");
    const Vec2 boardMinimum { 0.0f, 0.0f };
    const Vec2 boardMaximum { 12.0f, 8.0f };
    const auto same = [](const IslandShadowView& view, Vec2 minimum, Vec2 maximum) {
        return near(view.minimum.x, minimum.x) && near(view.minimum.y, minimum.y) &&
            near(view.maximum.x, maximum.x) && near(view.maximum.y, maximum.y);
    };
    // An ordinary view sees a little more than the board, and is itself.
    CHECK(same(islandShadowView(boardMinimum, boardMaximum,
            IslandShadowView { { -3.0f, -9.0f }, { 15.0f, 6.0f } }),
        { -3.0f, -9.0f }, { 15.0f, 6.0f }));
    // One that looks out over the horizon is given what is in reach.
    CHECK(same(islandShadowView(boardMinimum, boardMaximum, std::nullopt),
        { -islandShadowReach, -islandShadowReach },
        { 12.0f + islandShadowReach, 8.0f + islandShadowReach }));
    // One that sees to the far distance is kept to it.
    CHECK(same(islandShadowView(boardMinimum, boardMaximum,
            IslandShadowView { { -5.0f, -4000.0f }, { 900.0f, 20.0f } }),
        { -5.0f, -islandShadowReach }, { 12.0f + islandShadowReach, 20.0f }));
    // And one that looks away from the board has nothing, and no shadow.
    const IslandShadowView away = islandShadowView(boardMinimum, boardMaximum,
        IslandShadowView { { 300.0f, 300.0f }, { 340.0f, 320.0f } });
    CHECK(away.maximum.x < away.minimum.x);
    RenderFrameData lit = frame();
    slab(lit, 0, 0, 12, 8);
    CHECK(islandShadowLanes(lit, away) == IslandShadowLanes {});
    // What is in reach of a board is more than the grid has tiles for, and
    // is covered with larger nodes.
    const IslandShadowLanes far = islandShadowLanes(
        lit, islandShadowView(boardMinimum, boardMaximum, std::nullopt));
    CHECK(near(far.area.z, 0.25f));
    CHECK(islandShadowCover(far, { 6.0f, 4.0f }) > 0.5f);
}

void testAViewsLanesAreKeptUntilSomethingTheyDependOnChanges()
{
    TEST("aViewsLanesAreKeptUntilSomethingTheyDependOnChanges");
    RenderFrameData lit = frame();
    slant(lit, 0.7f, 1.1f);
    slab(lit, 0, 0, 12, 8);
    IslandShadowView view { { -2.0f, -2.0f }, { 14.0f, 10.0f } };
    IslandShadowCache cache;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 1);

    // The same frame again, and a hero walking across it, cost nothing.
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    RenderFrameData::Tile& hero = tile(lit, 3.0f, 3.0f, 0.0f, 1.0f);
    hero.renderableId = 9;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    lit.tiles.back().position.x = 3.4f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    // So does a pan that leaves the grid on the nodes it stood on.
    view.minimum.x += 0.2f;
    view.maximum.x += 0.2f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 1);

    // A pan that moves the grid by a node fills it again.
    view.minimum.x += 1.0f;
    view.maximum.x += 1.0f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 2);
    // So do a tile of the island that goes, the sun, and each setting.
    lit.tiles.erase(lit.tiles.begin());
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 3);
    slant(lit, 0.2f, 0.4f);
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 4);
    lit.lighting.islandShadow.softness = 3.0f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    lit.lighting.islandShadow.strength = 0.3f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    lit.lighting.islandShadow.below = 0.9f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    lit.lighting.islandShadow.drop = 2.0f;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 8);

    // Switched off it holds nothing, and switched on again it is filled.
    lit.lighting.islandShadow.enabled = false;
    CHECK(cache.lanes(lit, view) == IslandShadowLanes {});
    CHECK(cache.fills() == 8);
    lit.lighting.islandShadow.enabled = true;
    CHECK(cache.lanes(lit, view) == islandShadowLanes(lit, view));
    CHECK(cache.fills() == 9);
}

void testTheShaderReadsTheGridTheLanesBring()
{
    TEST("theShaderReadsTheGridTheLanesBring");
    const std::filesystem::path directory { SOKOBAN_TEST_SHADER_INCLUDE_DIR };
    const auto text = [](const std::filesystem::path& path) {
        std::ifstream file(path);
        return std::string {
            std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>() };
    };
    const std::string shadow = text(directory / "IslandShadow.glsl");
    const std::string block = text(directory / "SceneFrame.glsl");
    CHECK(!shadow.empty());
    CHECK(!block.empty());
    const auto width =
        glslInt(shadow, R"(const\s+int\s+islandShadowGridWidth\s*=\s*([0-9]+)\s*;)");
    const auto height =
        glslInt(shadow, R"(const\s+int\s+islandShadowGridHeight\s*=\s*([0-9]+)\s*;)");
    const auto lanes =
        glslInt(block, R"(uvec4\s+islandShadowGrid\s*\[\s*([0-9]+)\s*\])");
    CHECK(width && *width == static_cast<int>(islandShadowGridWidth));
    CHECK(height && *height == static_cast<int>(islandShadowGridHeight));
    CHECK(lanes && *lanes == static_cast<int>(islandShadowGridLanes));
}

} // namespace

int main()
{
    testNoShadowWithoutAnIslandASkyOrALight();
    testTheShadowIsTheIslandsShapeWithASoftEdge();
    testASlantingSunCastsATilesTopFurtherThanItsFoot();
    testTheDropSlidesTheShadowDownSun();
    testTheGridHoldsStillUnderAPanAndGrowsForAWideView();
    testAViewIsWhatItSeesOfThePlaneNearTheBoard();
    testAViewsLanesAreKeptUntilSomethingTheyDependOnChanges();
    testTheShaderReadsTheGridTheLanesBring();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "island_shadow: " << checks << " checks passed\n";
    return 0;
}
