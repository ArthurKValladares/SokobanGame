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
    TurretFire,
    EnemyAttack,
    HeroDeath,
    VoidFall,
    UnitDestroyed,
    HeroLanding,
    StoneImpact,
    MetalImpact,
    WoodImpact,
    IceImpact,
    WaterSplashLight,
    WaterSplashHeavy,
    WaterSkip,
    WitchSwap,
    CrystalForm,
    CrystalRelease,
    WardrobeChange,
    ProtectionOn,
    ProtectionOff,
    ProtectionHit,
    PuzzleComplete,
    CampaignComplete,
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
    // Reward tails can finish over the transition into the next world. Undo
    // and explicit cancellation still stop them with every other one-shot.
    bool survivesWorldChange = false;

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
    case GameplaySound::TurretFire: return "turret-fire";
    case GameplaySound::EnemyAttack: return "enemy-attack";
    case GameplaySound::HeroDeath: return "hero-death";
    case GameplaySound::VoidFall: return "void-fall";
    case GameplaySound::UnitDestroyed: return "unit-destroyed";
    case GameplaySound::HeroLanding: return "hero-landing";
    case GameplaySound::StoneImpact: return "stone-impact";
    case GameplaySound::MetalImpact: return "metal-impact";
    case GameplaySound::WoodImpact: return "wood-impact";
    case GameplaySound::IceImpact: return "ice-impact";
    case GameplaySound::WaterSplashLight: return "water-splash-light";
    case GameplaySound::WaterSplashHeavy: return "water-splash-heavy";
    case GameplaySound::WaterSkip: return "water-skip";
    case GameplaySound::WitchSwap: return "witch-swap";
    case GameplaySound::CrystalForm: return "crystal-form";
    case GameplaySound::CrystalRelease: return "crystal-release";
    case GameplaySound::WardrobeChange: return "wardrobe-change";
    case GameplaySound::ProtectionOn: return "protection-on";
    case GameplaySound::ProtectionOff: return "protection-off";
    case GameplaySound::ProtectionHit: return "protection-hit";
    case GameplaySound::PuzzleComplete: return "puzzle-complete";
    case GameplaySound::CampaignComplete: return "campaign-complete";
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
