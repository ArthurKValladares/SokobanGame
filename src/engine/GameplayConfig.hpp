#pragma once

#include "engine/Tuning.hpp"

namespace sokoban::config {

inline constexpr float stepDurationSeconds = 0.25f;
inline constexpr float minimumStepDurationSeconds = 0.05f;
inline constexpr float maximumStepDurationSeconds = 1.0f;
inline constexpr float waterStreamMovementDurationMultiplier = 2.0f;
inline constexpr float rockDrivenLilyPadMovementDurationMultiplier = 2.0f;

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
