#pragma once

#include "engine/LevelBackground.hpp"
#include "engine/Math.hpp"
#include "engine/render/RenderHandles.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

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

// Every model an island can be drawn from, in the order of
// backgroundIslandModelNames().
inline constexpr std::size_t backgroundIslandModelCount = 15;
using BackgroundIslandModels = std::array<RenderModel, backgroundIslandModelCount>;

[[nodiscard]] const std::array<std::string_view, backgroundIslandModelCount>&
backgroundIslandModelNames();
// The manifest's models under those names; a name it lacks stays the cube,
// which is never drawn as an island.
[[nodiscard]] BackgroundIslandModels resolveBackgroundIslandModels(
    const AssetManifest& manifest);

struct BackgroundIslandSettings {
    // The share of the world grid's places that hold an island. A level's
    // baked islands are not thinned by these.
    float density = 0.6f;
    float farDensity = 0.6f;
    float treeShare = 0.45f;
    // How far an island rises and falls, in tiles.
    float bob = 0.35f;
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

// As many as the sky's push constants have room for.
inline constexpr std::size_t backgroundIslandMistSphereCount = 7;

struct BackgroundIslandField {
    std::vector<BackgroundIslandDraw> draws;
    // The islands nearest the middle of the view, for the mist.
    std::array<Vec4, backgroundIslandMistSphereCount> mistSpheres {};
    uint32_t mistSphereCount = 0;
    uint32_t islandCount = 0;
};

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
