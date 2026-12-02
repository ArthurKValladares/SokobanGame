#pragma once

#include "engine/Math.hpp"
#include "engine/Tuning.hpp"

#include <cstdint>

namespace sokoban::config {

// Lights that light. A turret's flame, a portal and an energy gate glow, and
// with this on each also lights what stands near it: the ground, the walls,
// the heroes and the air, in its own colour. They are ordinary point lights
// without shadows, taken from the eight a frame has after the lights a
// level's decorations bring.
inline constexpr bool effectLightsEnabled = true;

SOKOBAN_TUNING_SECTION(effectLightsTuning,
    "Effect lights", "src/engine/EffectLightConfig.hpp", "effectLights");

// The most of the frame's eight lights the glowing things may take: all
// that a level's decorations, which come first, have left. Every lit pixel
// tests every light, and so does every step through the mist, so this is
// the number to lower should they cost too much. When a view holds more
// glowing things than there is room for, the flames come first, then the
// portals, then the gates, and within each the brightest in view; the
// second light of a long flame comes last of all.
SOKOBAN_TUNABLE_UINT(effectLightsTuning, effectLightsLimit, 8, 0, 8);

// A turret's flame. The fire draws its own colours; this is the colour of
// the light it throws. The intensity is the light's radiance one tile away
// and the range is where it has faded to nothing; a flame's range grows by
// a third of the length its light stands for, which is the whole jet, or
// half of one long enough to have two lights. Flicker is how far the light
// dips, as a share, while the fire burns.
SOKOBAN_TUNABLE_COLOR3(effectLightsTuning, effectLightFlameColor, 1.0f, 0.52f, 0.2f);
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightFlameIntensity, 2.2f, 0.0f, 12.0f);
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightFlameRange, 3.2f, 0.5f, 10.0f);
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightFlameFlicker, 0.18f, 0.0f, 0.6f);

// A portal, in its link colour, from just inside its doorway.
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightPortalIntensity, 1.3f, 0.0f, 12.0f);
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightPortalRange, 2.6f, 0.5f, 10.0f);

// A closed energy gate, in its own colour, from the middle of its cell. A
// row of gate cells shares one light, a little brighter and wider than a
// single cell's.
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightGateIntensity, 0.9f, 0.0f, 12.0f);
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightGateRange, 2.4f, 0.5f, 10.0f);

// A beam of light, in its own colour. One light stands for a run of the
// beam and two for a long one, as for a flame, and its range grows with the
// length it stands for.
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightBeamIntensity, 1.0f, 0.0f, 12.0f);
SOKOBAN_TUNABLE_FLOAT(effectLightsTuning, effectLightBeamRange, 2.2f, 0.5f, 10.0f);

} // namespace sokoban::config
