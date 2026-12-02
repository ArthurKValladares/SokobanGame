#include "engine/MirrorParticleEffect.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/render/MirrorConfig.hpp"

namespace sokoban {
namespace {

ParticleEffectDefinition makeSwapParticleEffect(
    const AssetManifest& manifest, Vec4 color)
{
    ParticleEffectDefinition effect {
        .color = color,
        .particleCount = config::mirrorSwapSmokeParticleCount,
        .lifetimeSeconds = config::mirrorSwapSmokeLifetimeSeconds,
        .initialSize = {
            config::mirrorSwapSmokeInitialSize.x *
                config::mirrorSwapSmokeScale,
            config::mirrorSwapSmokeInitialSize.y *
                config::mirrorSwapSmokeScale,
        },
        .finalSize = {
            config::mirrorSwapSmokeFinalSize.x *
                config::mirrorSwapSmokeScale,
            config::mirrorSwapSmokeFinalSize.y *
                config::mirrorSwapSmokeScale,
        },
        .spawnRadius = config::mirrorSwapSmokeSpawnRadius,
        .minimumVelocity = config::mirrorSwapSmokeMinimumVelocity,
        .maximumVelocity = config::mirrorSwapSmokeMaximumVelocity,
        .minimumAngularVelocity =
            config::mirrorSwapSmokeMinimumAngularVelocity,
        .maximumAngularVelocity =
            config::mirrorSwapSmokeMaximumAngularVelocity,
        .drawOnTop = config::mirrorSwapSmokeDrawOnTop,
    };
    effect.category = ParticleEffectCategory::Smoke;
    effect.textures.reserve(config::mirrorSwapSmokeTextureNames.size());
    for (std::string_view name : config::mirrorSwapSmokeTextureNames) {
        effect.textures.push_back(manifest.textureIdByName(name));
    }
    return effect;
}

} // namespace

ParticleEffectDefinition makeMirrorSwapParticleEffect(
    const AssetManifest& manifest)
{
    return makeSwapParticleEffect(
        manifest,
        {
            config::mirrorBeamCoreColor.x,
            config::mirrorBeamCoreColor.y,
            config::mirrorBeamCoreColor.z,
            config::mirrorSwapSmokeOpacity,
        });
}

ParticleEffectDefinition makeWitchSwapParticleEffect(
    const AssetManifest& manifest)
{
    return makeSwapParticleEffect(manifest, config::witchSwapSmokeColor);
}

ParticleEffectDefinition makeCrystalChangeParticleEffect(
    const AssetManifest& manifest)
{
    auto effect = makeSwapParticleEffect(manifest, { 0.80f, 0.86f, 0.82f, 0.62f });
    effect.particleCount = 4;
    effect.category = ParticleEffectCategory::Generic;
    effect.lifetimeSeconds = { 0.25f, 0.45f };
    effect.initialSize = { 0.20f, 0.32f };
    effect.finalSize = { 0.42f, 0.62f };
    effect.spawnRadius = 0.12f;
    return effect;
}

} // namespace sokoban
