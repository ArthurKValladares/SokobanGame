#pragma once

#include "engine/ActionPlan.hpp"
#include "engine/GameplayFeedback.hpp"
#include "engine/GameplaySound.hpp"

#include <vector>

namespace sokoban {

// Contact positions are surface centres, shared with the drawn rings and dust.
// Times are local to the recorded action, including each platform travel leg.
struct WaterContact {
    Vec3 position {};
    EntityTarget target;
    float triggerSeconds = 0.0f;
    bool skip = false;
    bool heavy = false;
    float intensity = 1.0f;
};

// Implemented alongside the presentation's existing platform timing helpers.
[[nodiscard]] std::vector<float> physicalActionLegEnds(
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds);

[[nodiscard]] std::vector<WaterContact> waterEntryContacts(
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds = config::stepDurationSeconds);
[[nodiscard]] std::vector<WaterContact> waterSkipContacts(
    const Puzzle& puzzle,
    const ActionPlan& action);

// Physical events remain available to audio when dust is disabled.
[[nodiscard]] std::vector<GameplayFeedbackCue> physicalFeedbackCues(
    const Puzzle& puzzle,
    const ActionPlan& action);

void appendPhysicalSoundCues(
    std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle,
    const ActionPlan& action,
    const std::vector<GameState>& legs,
    float mechanicalDurationSeconds,
    float activationStepSeconds = config::stepDurationSeconds);

} // namespace sokoban
