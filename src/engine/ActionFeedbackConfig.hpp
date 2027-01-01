#pragma once

#include "engine/Tuning.hpp"

#include <array>
#include <string_view>

namespace sokoban::config {

// What the world does back when something is done to it: dust where a stone
// is shoved off its spot, where a unit lands from a drop and under a walking
// hero's feet, and a shove at whatever a hero walks into that will not move.
// It is drawn and nothing else. No rule reads it, undo does not replay it,
// and a checkpoint does not carry it.
inline constexpr bool actionFeedbackEnabled = true;

// Drawn by tools/make_dust_puffs.py: plain soft puffs in the style of the
// tile decorations. The particle pack's smoke is photographic, and at this
// size reads as grain.
inline constexpr std::array<std::string_view, 4> actionFeedbackDustTextureNames {
    "DustPuff01", "DustPuff02", "DustPuff03", "DustPuff04",
};

SOKOBAN_TUNING_SECTION(actionFeedbackTuning,
    "Action feedback", "src/engine/ActionFeedbackConfig.hpp", "actionFeedback");

// How far a blocked hero leans toward the obstacle, in tiles, and how long
// the lean and the way back take together. The hero shoves at the obstacle
// for that long too, with the push animation.
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackBumpDistance, 0.1f, 0.0f, 0.3f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackBumpSeconds, 0.22f, 0.05f, 0.6f);
// The dust is not lit, so its colour is what is seen: the ground's own pale
// earth, a little brighter than the ground in the sun.
SOKOBAN_TUNABLE_COLOR3(actionFeedbackTuning, actionFeedbackDustColor, 0.82f, 0.74f, 0.6f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackDustOpacity, 0.6f, 0.0f, 1.0f);
// Scales every puff. The three effects keep their proportions to each other.
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackDustSize, 1.0f, 0.2f, 3.0f);
// How long the longest-lived puff of a landing hangs in the air. The other
// effects are shorter by fixed shares.
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackDustSeconds, 0.6f, 0.1f, 2.0f);
// Scales the puff under each footstep on top of the size above. Zero leaves
// walking without dust.
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackFootstepSize, 1.0f, 0.0f, 3.0f);

// A compact electric burst marks each endpoint of a longer hero step.
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackTeleportSeconds, 0.28f, 0.1f, 0.6f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackTeleportSize, 1.0f, 0.2f, 2.0f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackTeleportEmissiveStrength, 2.8f, 0.0f, 8.0f);

// The destination of a rejected teleport flashes red, even when the beam
// supplying the attempt is another color.
SOKOBAN_TUNABLE_COLOR3(actionFeedbackTuning, actionFeedbackTeleportBlockedColor, 1.0f, 0.04f, 0.025f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackTeleportBlockedSeconds, 0.24f, 0.1f, 0.6f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackTeleportBlockedSize, 1.0f, 0.2f, 2.0f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackTeleportBlockedEmissiveStrength, 2.2f, 0.0f, 8.0f);

// A hero in orange light that cannot land where its step would take it: a red
// ghost of it stands there, and the hero is tinted with the same red. The
// tint is how much of the hero's own look the red takes at its strongest.
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackRefusedSeconds, 0.6f, 0.1f, 1.5f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackRefusedTint, 0.62f, 0.0f, 1.0f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, actionFeedbackRefusedGhostOpacity, 0.9f, 0.0f, 1.0f);

// A Witch changing places with something: both turn into her light, burn away
// while they fly past each other and come back together. How long each takes
// to go and, after it has arrived, to be solid again.
SOKOBAN_TUNABLE_COLOR3(actionFeedbackTuning, witchSwapColor, 0.56f, 0.16f, 1.0f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, witchSwapVanishSeconds, 0.05f, 0.0f, 0.2f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, witchSwapSettleSeconds, 0.45f, 0.05f, 1.5f);
SOKOBAN_TUNABLE_FLOAT(actionFeedbackTuning, witchSwapEmissiveStrength, 2.4f, 0.0f, 8.0f);
// How far apart the two threads of light that each leaves behind are knotted.
inline constexpr float witchSwapTrailSpacing = 0.2f;

} // namespace sokoban::config
