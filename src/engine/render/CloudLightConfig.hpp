#pragma once

#include "engine/Math.hpp"
#include "engine/Tuning.hpp"

namespace sokoban::config {

// The Lighting panel's session toggle starts from this.
inline constexpr bool cloudLightEnabled = true;

// Every value below is live-tunable in developer builds (Developer Tools >
// Tuning > Cloud light), and Save writes the edited literals back into this
// file. See engine/Tuning.hpp for the declaration format.
SOKOBAN_TUNING_SECTION(cloudLightTuning,
    "Cloud light", "src/engine/render/CloudLightConfig.hpp", "cloudLight");

// Sunlight broken up by the clouds the sky draws. The sun gets through
// wherever the picture shows a way through the clouds and is dimmed where
// one stands behind, for every surface and every medium, laid out along the
// sun's rays, so the bright pools on the ground sit exactly where the shafts
// in the air come down. Only the sun is dimmed. Ambient light, point lights
// and cast shadows are left as they are.
//
// There is nothing here for the pattern's size, its shapes or its drift:
// those are the clouds' own, and are tuned where the sky is, in
// shaders/include/SkyCloudLayer.glsl.
//
// How much darker a surface gets under a cloud. Keep this low: the board is a
// puzzle first, and pools of light that are strong enough to notice at a
// glance are strong enough to be mistaken for something that matters.
SOKOBAN_TUNABLE_FLOAT(
    cloudLightTuning, cloudLightSurfaceStrength, 0.3f, 0.0f, 1.0f);
// The same for the air: the island mist and the atmosphere. This is what
// turns the mist's even glow into separate shafts, so it can go much further
// than the surfaces do.
SOKOBAN_TUNABLE_FLOAT(
    cloudLightTuning, cloudLightMediumStrength, 0.85f, 0.0f, 1.0f);
// How much brighter the air glows inside a gap. The clouds take a good part
// of the sun away, and this gives some of that back where it still falls,
// so the mist keeps most of the brightness it was tuned to and the shafts
// gain contrast. The surfaces get no such lift: a board is never brighter
// than its sun.
SOKOBAN_TUNABLE_FLOAT(
    cloudLightTuning, cloudLightMediumGain, 1.35f, 1.0f, 3.0f);
// The share of a gap's light the air keeps far from any cloud. Beside a
// cloud it keeps all of it. Most of the sky is open, and an even glow in
// all of it hides the clouds it comes past and shows no shaft at all; held
// back out in the open, the light that is left stands along each cloud's
// edge and streams away from it down-sun, which is what reads as rays. At 1
// every gap glows evenly. The surfaces always take a gap whole.
SOKOBAN_TUNABLE_FLOAT(
    cloudLightTuning, cloudLightMediumOpenSky, 0.4f, 0.0f, 1.0f);

} // namespace sokoban::config
