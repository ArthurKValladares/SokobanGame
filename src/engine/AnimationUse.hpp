#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace sokoban {

// Stable semantic call sites owned by code. The JSON catalog must contain
// exactly one binding for every value in this enum, so adding a new animation
// use cannot silently bypass authoring and validation.
enum class AnimationUse : uint8_t {
    PlayerIdle,
    PlayerMove,
    PlayerPush,
    PlayerPull,
    PlayerDeath,
    PlayerDeadIdle,
    EnemyIdle,
    EnemyAttack,
    // Heroes and enemies that a bard's song reaches, standing and on the move.
    SongDance,
    SongDanceMove,
    MirrorPreviewPlayerIdle,
    MirrorPreviewPlayerDeadIdle,
    EditorPlayerIdle,
    EditorEnemyIdle,
    ThumbnailPlayerIdle,
    ThumbnailEnemyIdle,
    Count,
};

struct AnimationUseDefinition {
    AnimationUse use;
    std::string_view id;
    std::string_view label;
};

[[nodiscard]] std::span<const AnimationUseDefinition>
animationUseDefinitions();
[[nodiscard]] std::string_view animationUseId(AnimationUse use);

} // namespace sokoban
