#pragma once

#include "engine/Tuning.hpp"

namespace sokoban::config {

// The Lighting panel's session toggle starts from this.
inline constexpr bool islandShadowEnabled = true;

// Every value below is live-tunable in developer builds (Developer Tools >
// Tuning > Island shadow), and Save writes the edited literals back into
// this file. See engine/Tuning.hpp for the declaration format.
SOKOBAN_TUNING_SECTION(islandShadowTuning,
    "Island shadow", "src/engine/render/IslandShadowConfig.hpp", "islandShadow");

// The island's shadow on the sea of cloud: a soft dark patch on the sky's
// nearest bank, down-sun of the board, in the shape of what the board hides
// of the sun.
//
// How much of its light the nearest bank loses where the shadow is whole.
SOKOBAN_TUNABLE_FLOAT(
    islandShadowTuning, islandShadowStrength, 0.65f, 0.0f, 1.0f);
// The share of that the two banks under it and the air between them lose.
// At 0 the shadow lies on the nearest bank alone and shows only where that
// bank has cloud; some of it underneath keeps the patch in one piece across
// the gaps.
SOKOBAN_TUNABLE_FLOAT(
    islandShadowTuning, islandShadowBelow, 0.5f, 0.0f, 1.0f);
// How far under the board the shadow is drawn, in tiles. The further down,
// the further the patch stands off from the island along the sun, and the
// more it leaves the picture.
//
// The nearest bank is 26 tiles down (skyCloudBankHeight), and a shadow drawn
// there is where the sun really puts it: more than thirty tiles down-sun of
// the island, and out of the picture from every camera the game uses. So
// the patch is drawn as on a plane this far under the board instead, which
// is what brings it in beside the island; it still darkens the clouds, and
// it still leans the way the sun does from every side.
SOKOBAN_TUNABLE_FLOAT(
    islandShadowTuning, islandShadowDrop, 2.5f, 0.0f, 40.0f);
// The width of the shadow's soft edge, in tiles: about how far out from
// the island's outline it has faded to nothing, and how far in it is whole.
// The grid it is kept in is a tile to the node, which is why this does not
// go much below one.
SOKOBAN_TUNABLE_FLOAT(
    islandShadowTuning, islandShadowSoftness, 1.8f, 0.5f, 8.0f);

} // namespace sokoban::config
