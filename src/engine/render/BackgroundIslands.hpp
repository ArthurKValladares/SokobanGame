#pragma once

#include "engine/FrameArray.hpp"
#include "engine/LevelBackground.hpp"
#include "engine/Math.hpp"
#include "engine/render/RenderHandles.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace sokoban {

class AssetManifest;

// Islands that float far below the board as scenery.
//
// A few models make many islands: every island is one of the catalogue's
// three bodies turned, scaled and sunk to its own depth, with its own choice
// of trees on the body's tree places. Nothing here is gameplay: no island is
// ever at the board's height.
//
// Where the islands stand comes from one of two places. A level's own are
// baked when the level is saved (BackgroundIslandBake.hpp), against a map of
// what its terrain hides, and expandBackgroundIslands draws that list. A
// world too wide for one camera, the overworld, has none baked:
// placeBackgroundIslands stands its islands on two lattices fixed in the
// world, a middle layer and a far one, and a seed decides which places are
// taken and by what.
//
// The models, their tree places and their names come from
// BackgroundIslandCatalog.hpp, which tools/make_background_islands.py writes.
//
// Some islands have a waterfall. It pours from a pond: one more model of
// the kit, a ring of stones round a sheet of water, laid on one of the few
// columns of the island's rim that are wide enough for it, with the gap in
// its bank toward the edge. Which column, and which of its open sides, comes
// from the island's key and the same catalogue. The falling water has no
// model: it is particles that background_island_waterfall.vert.glsl moves by
// the clock alone.
//
// A level says which biome its islands are of (LevelBackground.hpp). Each
// biome is the same kit dressed as another place: sixteen models of its own
// under the same names behind a prefix, on the same columns, so that one
// catalogue serves them all and an island stands where it stood whatever it
// is dressed as. tools/make_background_island_biomes.py builds them.

// Every model an island can be drawn from, in the order of
// backgroundIslandModelNames().
inline constexpr std::size_t backgroundIslandModelCount = 16;
using BackgroundIslandModels = std::array<RenderModel, backgroundIslandModelCount>;

[[nodiscard]] const std::array<std::string_view, backgroundIslandModelCount>&
backgroundIslandModelNames(IslandBiome biome = IslandBiome::Woodland);
// The manifest's models under those names; a name it lacks stays the cube,
// which is never drawn as an island.
[[nodiscard]] BackgroundIslandModels resolveBackgroundIslandModels(
    const AssetManifest& manifest, IslandBiome biome);

// What fills a biome's ponds and pours out of them. The waterfall's shaders
// know each by the same number
// (shaders/include/BackgroundIslandWaterfall.glsl). A biome without one
// still has its pond where another has a waterfall, frozen over or dry, and
// nothing falls from it.
enum class BackgroundIslandLiquid : uint8_t { Water, Lava, BogWater, JungleWater, None };

[[nodiscard]] BackgroundIslandLiquid backgroundIslandLiquid(IslandBiome biome);

struct BackgroundIslandSettings {
    // Whose plants the islands carry, and what their ponds hold.
    IslandBiome biome = IslandBiome::Woodland;
    // The share of the world grid's places that hold an island. A level's
    // baked islands are not thinned by these.
    float density = 0.6f;
    float farDensity = 0.6f;
    float treeShare = 0.45f;
    // How far an island rises and falls, in tiles.
    float bob = 0.35f;
    // The share of islands, baked or of the grid, that have a waterfall.
    float waterfallShare = 0.4f;
};

// What the camera sees: its eye and the rays through the view's four corners.
struct BackgroundIslandView {
    Vec3 eye {};
    std::array<Vec3, 4> cornerRays {};
};

struct BackgroundIslandDraw {
    // An index into BackgroundIslandModels.
    uint32_t model = 0;
    Mat4 worldFromModel = mat4Identity;
    // One per island, in [0, 1): its rocks drift by it.
    float seed = 0.0f;
    // The island's own scale, for what is measured in tiles on the model.
    float scale = 1.0f;
    // The island's centre and radius, for the mist that gathers round it.
    Vec4 sphere {};
};

// A waterfall pouring off an island, out of its pond. `worldFromFall` places
// the space its water moves in: the origin where the pond's water ends,
// just past the edge of the column and already turning down, +X out from
// the wall, +Y along the edge and +Z up, measured in the island model's
// tiles.
struct BackgroundIslandWaterfall {
    Mat4 worldFromFall = mat4Identity;
    // The island's, in [0, 1): no two falls move alike.
    float seed = 0.0f;
    // How far the water falls before the last of it is mist, and how wide
    // it is where it begins: as wide as the gap in the pond's bank.
    float fall = 0.0f;
    float width = 0.0f;
    // The island's centre and radius, for the mist that gathers round it.
    Vec4 sphere {};
};

// The particles one waterfall is drawn as, six vertices each. The shader
// that moves them has the same number
// (shaders/include/BackgroundIslandWaterfall.glsl).
inline constexpr uint32_t backgroundIslandWaterfallParticles = 80;

// As many as the sky's push constants have room for.
inline constexpr std::size_t backgroundIslandMistSphereCount = 7;

struct BackgroundIslandField {
    BackgroundIslandField() = default;
    // Holds its arrays in `arena`, with room for as many islands as either
    // function below fills a field with.
    explicit BackgroundIslandField(FrameArena& arena);

    void clear()
    {
        draws.clear();
        waterfalls.clear();
        mistSphereCount = 0;
        islandCount = 0;
    }

    FrameArray<BackgroundIslandDraw> draws;
    // At most one for an island, and for most none. An island that has one
    // has its pond among the draws.
    FrameArray<BackgroundIslandWaterfall> waterfalls;
    // The islands nearest the middle of the view, for the mist.
    std::array<Vec4, backgroundIslandMistSphereCount> mistSpheres {};
    uint32_t mistSphereCount = 0;
    uint32_t islandCount = 0;
};

// What the arena of one BackgroundIslandField needs.
[[nodiscard]] std::size_t backgroundIslandFieldArenaBytes();

// The heights islands' rims lie between, for whoever needs the range.
inline constexpr float backgroundIslandNearestHeight = -30.0f;
inline constexpr float backgroundIslandFarthestHeight = -86.0f;

// One of the two layers islands stand in: the heights their rims lie
// between, how large they are, and whether each is drawn as its one merged
// model. The bake and the world grid share them.
struct BackgroundIslandLayer {
    float top = 0.0f;
    float bottom = 0.0f;
    float smallest = 1.0f;
    float largest = 1.0f;
    bool farCopies = false;
};
inline constexpr std::array<BackgroundIslandLayer, 2> backgroundIslandLayers { {
    { backgroundIslandNearestHeight, -46.0f, 0.85f, 1.25f, false },
    { -62.0f, backgroundIslandFarthestHeight, 1.30f, 1.90f, true },
} };

// How many island models there are, and how far an island of a kind reaches
// from the middle of its rim at scale one: sideways, up and down.
[[nodiscard]] std::size_t backgroundIslandKindCount();
struct BackgroundIslandExtent {
    float radius = 0.0f;
    float peak = 0.0f;
    float keelDepth = 0.0f;
};
[[nodiscard]] BackgroundIslandExtent backgroundIslandExtent(std::size_t kind);

// Fills `field` with a level's baked islands as they stand at `seconds` on
// the effect clock, leaving out those wholly outside the view. An island of
// a kind there is no model for is left out too.
void expandBackgroundIslands(
    std::span<const BackgroundIsland> islands,
    const BackgroundIslandView& view,
    float seconds,
    const BackgroundIslandSettings& settings,
    BackgroundIslandField& field);

// Fills `field` with the world grid's islands in view at `seconds` on the
// effect clock. The same seed, view and time always give the same field.
void placeBackgroundIslands(
    uint32_t seed,
    const BackgroundIslandView& view,
    float seconds,
    const BackgroundIslandSettings& settings,
    BackgroundIslandField& field);

} // namespace sokoban
