#pragma once

namespace sokoban::config {

// Defaults for a newly created player profile. Runtime values are persisted.
inline constexpr float masterVolume = 0.03f;
inline constexpr float musicVolume = 0.5f; // relative to master
inline constexpr float soundVolume = 1.0f;
inline constexpr float minimumVolume = 0.0f;
inline constexpr float maximumVolume = 1.0f;

// Per-sound-set volumes live in assets/manifest.json (sound entries).
inline constexpr float footstepIntervalSeconds = 0.2f;
inline constexpr float minimumFootstepIntervalSeconds = 0.01f;
inline constexpr float maximumFootstepIntervalSeconds = 1.0f;
inline constexpr int maximumFootstepsPerUpdate = 4;

// Each sound set can overlap this many independent one-shots. Decoded PCM is
// shared; playback cursors are allocated at startup and reused without work on
// the audio callback or allocations when an action requests a sound.
inline constexpr int maximumOneShotVoicesPerSet = 8;

// Smooth proximity gains across teleports, hero switches and frame boundaries.
inline constexpr float atmosphereResponseSeconds = 0.06f;

} // namespace sokoban::config
