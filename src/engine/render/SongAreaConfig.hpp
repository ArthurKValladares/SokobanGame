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

} // namespace sokoban::config
