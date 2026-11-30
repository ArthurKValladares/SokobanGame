#pragma once

#include "engine/EntityId.hpp"
#include "engine/Math.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace sokoban {

enum class GameplaySound : uint8_t {
    PortalTravel,
    MinecartGateOpen,
    GateOpen,
    GateClose,
    RotatorTurn,
    PressurePlatePress,
    PressurePlateRelease,
    ButtonPress,
};

enum class SoundMaterial : uint8_t {
    Unknown,
    Stone,
    Metal,
    Wood,
    Ice,
    Crystal,
    Water,
};

// World-space context is carried with the event, so delayed cues retain the
// location and identity of the source that scheduled them.
struct SoundSource {
    std::optional<Vec3> position;
    std::optional<EntityTarget> entity;
    SoundMaterial material = SoundMaterial::Unknown;
    float intensity = 1.0f;

    bool operator==(const SoundSource&) const = default;
};

struct GameplaySoundEvent {
    GameplaySound sound;
    SoundSource source;

    bool operator==(const GameplaySoundEvent&) const = default;
};

[[nodiscard]] constexpr std::string_view soundSetName(GameplaySound sound)
{
    switch (sound) {
    case GameplaySound::PortalTravel: return "portal-travel";
    case GameplaySound::MinecartGateOpen: return "minecart-gate-open";
    case GameplaySound::GateOpen: return "gate-open";
    case GameplaySound::GateClose: return "gate-close";
    case GameplaySound::RotatorTurn: return "rotator-turn";
    case GameplaySound::PressurePlatePress: return "pressure-plate-press";
    case GameplaySound::PressurePlateRelease: return "pressure-plate-release";
    case GameplaySound::ButtonPress: return "button-press";
    }
    return {};
}

// Transient, action-local timing. Neither cues nor their delivery state enter
// undo history or checkpoints, so loading and rewinding cannot replay effects.
struct GameplaySoundCue {
    GameplaySound sound;
    float triggerSeconds = 0.0f;
    bool emitted = false;
    SoundSource source;

    bool operator==(const GameplaySoundCue&) const = default;
};

} // namespace sokoban
