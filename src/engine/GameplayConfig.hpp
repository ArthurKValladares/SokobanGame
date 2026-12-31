#pragma once

#include "engine/Tuning.hpp"

namespace sokoban::config {

inline constexpr float stepDurationSeconds = 0.25f;
inline constexpr float minimumStepDurationSeconds = 0.05f;
inline constexpr float maximumStepDurationSeconds = 1.0f;
// How many steps long a lily pad takes for one tile, 0.8 seconds at the usual speed,
// whether a current carries it or a stone has set it going.
inline constexpr float lilyPadMovementDurationMultiplier = 3.2f;

SOKOBAN_TUNING_SECTION(robotPatrolTuning,
    "Robots", "src/engine/GameplayConfig.hpp", "robotPatrol");

SOKOBAN_TUNABLE_FLOAT(
    robotPatrolTuning, robotPatrolSecondsPerTile, 0.5f, 0.05f, 3.0f);
SOKOBAN_TUNABLE_FLOAT(
    robotPatrolTuning, robotPatrolPauseSeconds, 0.5f, 0.0f, 3.0f);

SOKOBAN_TUNING_SECTION(gameplayTimeTuning,
    "Falling and time", "src/engine/GameplayConfig.hpp", "gameplayTime");

// How long a unit in the air takes to come down one layer.
SOKOBAN_TUNABLE_FLOAT(
    gameplayTimeTuning, fallSecondsPerLayer, 0.075f, 0.02f, 1.0f);
// How long a unit that a mirror put down on its side lies there before pink light
// takes it along from a floor. The light takes it in the middle of its action.
inline constexpr float overturnedInLightSeconds = 0.2f;
// How long such a unit is seen lying, and how long it takes to get up. Nothing
// waits for either.
inline constexpr float overturnedHoldSeconds = 0.1f;
inline constexpr float overturnedRiseSeconds = 0.2f;
// How many times faster one gets up that is told to walk.
inline constexpr float overturnedHurry = 4.0f;
// How many of a hero's steps a running hero takes in the time of one.
SOKOBAN_TUNABLE_FLOAT(
    gameplayTimeTuning, runSpeedMultiplier, 2.0f, 1.0f, 4.0f);
// How fast time goes while its keys are held.
inline constexpr float fastTimeScaleMaximum = 8.0f;
SOKOBAN_TUNABLE_FLOAT(
    gameplayTimeTuning, fastTimeScale, 3.0f, 1.0f, fastTimeScaleMaximum);
SOKOBAN_TUNABLE_FLOAT(
    gameplayTimeTuning, slowTimeScale, 0.125f, 0.05f, 1.0f);

} // namespace sokoban::config
