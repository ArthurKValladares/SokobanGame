#pragma once

#include <numbers>

namespace sokoban::config {

// The area that a bard's song reaches, in tiles: two cells to every side of the
// bard, and two layers up and down.
inline constexpr float songAreaSize = 5.0f;
inline constexpr float songCornerRadius = 0.6f;
inline constexpr int songCornerSegments = 8;
// How far the sheet of music rises over the ground, and how far its light hangs
// below where the ground drops.
inline constexpr float songSheetHeight = 1.45f;
inline constexpr float songVeilDepth = 2.0f;
// How far the sheet leans away from the bard, in tiles for each tile it rises.
// Seen from above, an upright sheet shows only its edge at the sides, and what
// leans toward the camera is upside down, so that depends on where the camera is.
inline constexpr float songLeanSideways = 0.38f;
inline constexpr float songLeanAway = 0.0f;
inline constexpr float songLeanNear = -0.10f;

inline constexpr float songSideLength = songAreaSize - 2.0f * songCornerRadius;
inline constexpr float songCornerLength = songCornerRadius * std::numbers::pi_v<float> / 2.0f;
inline constexpr float songBorderLength = 4.0f * (songSideLength + songCornerLength);

// The tempo of the bard's music, "Alpha Dance". The dance clips are made for it
// (tools/make_dance_animation.py) and the notes jump to it (song_area.frag.glsl).
inline constexpr float songBeatsPerSecond = 130.0f / 60.0f;
// How long the area takes to come and go when the hero being played changes.
inline constexpr float songFadeSeconds = 0.22f;
// Objects that the song moves bob on the beat: how far they rise, in tiles, and
// how much taller and shorter that makes them. What they gain in height they
// lose half of in width.
inline constexpr float songBopRise = 0.05f;
inline constexpr float songBopStretch = 0.055f;

} // namespace sokoban::config
