#pragma once

#include "engine/Math.hpp"
#include "engine/render/RenderHandles.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace sokoban {

class AssetManifest;

// Islands that float far below the board as scenery.
//
// A few models make many islands: every island is one of the catalogue's
// three bodies turned, scaled and sunk to its own depth, with its own choice
// of trees on the body's tree places. Islands stand on two lattices fixed in
// the world, a middle layer and a far one, so they keep their places while
// the camera moves; the seed decides which places are taken and by what.
// Nothing here is gameplay: no island is ever at the board's height.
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

// Fills `field` with the islands in view at `seconds` on the effect clock.
// The same seed, view and time always give the same field.
void placeBackgroundIslands(
    uint32_t seed,
    const BackgroundIslandView& view,
    float seconds,
    const BackgroundIslandSettings& settings,
    BackgroundIslandField& field);

} // namespace sokoban
