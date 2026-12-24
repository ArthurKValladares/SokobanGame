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
    BlockedBump,
    HeroSelect,
    Undo,
    Restart,
    LockEngage,
    LockRelease,
    GoalEnter,
    GoalLeave,
    LeverOn,
    LeverOff,
    MinecartDepart,
    MinecartArrive,
    ElevatorDepart,
    ElevatorArrive,
    MinecartGateClose,
    RobotReverse,
    BardMove,
    LadderStep,
    BookOpen,
    BookClose,
    WorldEnter,
    WorldReturn,
    WorldDiscover,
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

struct MovementLoopState {
    bool robotTravel = false;
    bool iceSlide = false;
    bool lilyDrift = false;
    bool minecartTravel = false;
    bool elevatorTravel = false;
};

// What the world on screen sounds like while it goes on, as opposed to the
// sounds of what happens in it. Default-constructed for a world that is
// paused, covered or not there.
struct ContinuousSounds {
    // A hero whose steps nothing tracks is walking on the ground. Heroes the
    // footfall tracker follows sound their own contacts.
    bool walking = false;
    // A stone is scraping the ground, whatever moves it.
    bool stoneScraping = false;
    MovementLoopState movement;
    // Where the board's atmosphere is heard from, in tiles, height included.
    // None silences it.
    std::optional<Vec3> listener;
};

// World-space context is carried with the event, so delayed cues retain the
// location and identity of the source that scheduled them.
struct SoundSource {
    std::optional<Vec3> position;
    std::optional<EntityTarget> entity;
    SoundMaterial material = SoundMaterial::Unknown;
    float intensity = 1.0f;
    // Reward and transition tails can finish over a world change. Undo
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
    case GameplaySound::BlockedBump: return "blocked-bump";
    case GameplaySound::HeroSelect: return "hero-select";
    case GameplaySound::Undo: return "undo";
    case GameplaySound::Restart: return "restart";
    case GameplaySound::LockEngage: return "lock-engage";
    case GameplaySound::LockRelease: return "lock-release";
    case GameplaySound::GoalEnter: return "goal-enter";
    case GameplaySound::GoalLeave: return "goal-leave";
    case GameplaySound::LeverOn: return "lever-on";
    case GameplaySound::LeverOff: return "lever-off";
    case GameplaySound::MinecartDepart: return "minecart-depart";
    case GameplaySound::MinecartArrive: return "minecart-arrive";
    case GameplaySound::ElevatorDepart: return "elevator-depart";
    case GameplaySound::ElevatorArrive: return "elevator-arrive";
    case GameplaySound::MinecartGateClose: return "minecart-gate-close";
    case GameplaySound::RobotReverse: return "robot-reverse";
    case GameplaySound::BardMove: return "bard-move";
    case GameplaySound::LadderStep: return "ladder-step";
    case GameplaySound::BookOpen: return "book-open";
    case GameplaySound::BookClose: return "book-close";
    case GameplaySound::WorldEnter: return "world-enter";
    case GameplaySound::WorldReturn: return "world-return";
    case GameplaySound::WorldDiscover: return "world-discover";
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
