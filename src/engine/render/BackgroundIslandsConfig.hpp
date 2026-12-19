#pragma once

#include "engine/Math.hpp"
#include "engine/Tuning.hpp"

namespace sokoban::config {

// Islands that float far below the board as scenery, the mist that gathers
// round them and their drifting rocks. See BackgroundIslands.hpp.
inline constexpr bool backgroundIslandsEnabled = true;

SOKOBAN_TUNING_SECTION(backgroundIslandsTuning,
    "Background islands", "src/engine/render/BackgroundIslandsConfig.hpp",
    "backgroundIslands");

// The share of the middle layer's places that hold an island, and of the
// far layer's.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsDensity, 0.6f, 0.0f, 1.0f);
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsFarDensity, 0.6f, 0.0f, 1.0f);
// The share of an island's tree places that carry a tree.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsTreeShare, 0.34f, 0.0f, 1.0f);
// How far a loose rock drifts up and down, in tiles, and how far an island
// itself rises and falls.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsRockDrift, 0.45f, 0.0f, 2.0f);
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsBob, 0.35f, 0.0f, 2.0f);
// Haze taken on for each tile an island lies below the board, and how far
// the haze's colour follows the sky behind instead of plain lavender air.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsHaze, 0.01f, 0.0f, 0.05f);
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsHazeToSky, 0.65f, 0.0f, 1.0f);
// The mist sheets between the cloud banks: how thick they are where they
// form, and how strongly they gather round an island. With no island near,
// a sheet holds nothing.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsMistOpacity, 0.45f, 0.0f, 2.0f);
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsMistGather, 0.44f, 0.0f, 0.9f);
// How strongly the grain of each material is drawn over an island's paint:
// the beds of its rock, the cracks and tufts of its tops, the clumps of its
// foliage, the grooves of its bark. 0 leaves the paint plain.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsSurfaceDetail, 1.0f, 0.0f, 2.0f);
// The share of islands that have a waterfall, and how much its water hides
// of what is behind it: 1 as designed, 0 draws none. Which islands have one
// is each island's own, so a larger share adds falls and moves none.
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsWaterfallShare, 0.4f, 0.0f, 1.0f);
SOKOBAN_TUNABLE_FLOAT(
    backgroundIslandsTuning, backgroundIslandsWaterfallOpacity, 1.0f, 0.0f, 1.5f);

} // namespace sokoban::config
