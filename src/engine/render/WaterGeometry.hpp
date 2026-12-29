#pragma once

// Water geometry shared by frame building, presentation and gameplay. Kept
// apart from WaterConfig.hpp (the look) so tuning the look recompiles only the
// water renderer and its settings UI.
namespace sokoban::config {

inline constexpr float waterDepthBelowGround = 0.18f;
// Sunken supports sit in the water volume, leaving only their upper cap above
// the surface. Keep motion, settled geometry and mirror previews aligned.
inline constexpr float sunkenMovableDepthBelowGround = 1.0f;
// A plate under water lies on a ledge near the surface, or nobody would see it.
// A rock that has sunk in the same cell still hides it.
inline constexpr float plateHeightAboveWaterBed = 0.5f;
// The authored leaf is source scale, with a thin, walkable upper surface.
inline constexpr float lilyPadRideHeight = 0.070f;
inline constexpr float lilyPadPickHeight = 0.090f;
// How far from the shore the water keeps getting deeper, in tiles. A bed is
// flat, so this stands in for the slope of a real one.
inline constexpr int waterOffshoreLimitTiles = 5;
inline constexpr float waterExteriorMarginScale = 2.0f;
inline constexpr float waterExteriorMinimumMarginTiles = 4.0f;
inline constexpr float drownedPlayerDepthBelowGround = 1.0f;

} // namespace sokoban::config
