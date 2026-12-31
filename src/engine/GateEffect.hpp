#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/Puzzle.hpp"
#include "engine/ParticleConfig.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/RenderTypes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace sokoban {

inline void appendGateEffect(
    RenderFrameData& frame,
    const Puzzle::Gate& gate,
    const AssetManifest& manifest,
    float opacity,
    float animationTimeSeconds,
    std::optional<Vec3> previewColor = std::nullopt,
    // How much of the frame stays when the gate is open, to show where it is.
    float openFrame = 0.0f)
{
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    const bool open = opacity <= 0.001f;
    if (open && openFrame <= 0.0f) {
        return;
    }
    const float frameOpacity = openFrame + (1.0f - openFrame) * opacity;

    const float x = static_cast<float>(gate.cell.x);
    const float y = static_cast<float>(gate.cell.y);
    const float z = static_cast<float>(gate.cell.z);
    const Vec3 tint = gate.enemyGate ? enemyGateColor : previewColor.value_or(gate.color);
    const auto appendEnergyBox = [&](
                                     Vec2 position,
                                     Vec2 size,
                                     float baseElevation,
                                     float height,
                                     float alpha,
                                     RenderSurfaceEffect effect = RenderSurfaceEffect::GateEnergy) {
        frame.tiles.push_back({
            .cell = gate.cell,
            .position = position,
            .size = size,
            .color = { tint.x, tint.y, tint.z, alpha },
            .baseElevation = baseElevation,
            .height = height,
            .pickable = false,
            .showGrid = false,
            .affectsCameraFit = false,
            .effect = effect,
        });
    };

    // One shell, with the walkable lid flush with its neighbours. EffectLights
    // reads the first box's alpha to follow the gate as it opens.
    constexpr float one = 1.0f;
    constexpr float inset = config::gateEnergyInset;
    constexpr float length = one - inset * 2.0f;
    if (!open) {
        appendEnergyBox({ x + inset, y + inset }, { length, length }, z + inset, length,
            opacity * (gate.enemyGate ? config::enemyGateEnergyShellAlpha : config::gateEnergyShellAlpha),
            gate.enemyGate ? RenderSurfaceEffect::EnemyGateEnergy : RenderSurfaceEffect::GateEnergy);
    }

    // An open gate's frame is thinner, so it does not look like a shut one.
    const float thickness = std::lerp(openFrame > 0.0f ? config::gateOpenFrameThickness
        : config::gateEnergyEdgeThickness, config::gateEnergyEdgeThickness, opacity);
    const float farEdge = one - inset - thickness;
    const float upperEdge = z + one - inset - thickness;
    const float edgeAlpha = config::gateEnergyEdgeAlpha * frameOpacity;
    for (float edgeY : std::array { y + inset, y + farEdge }) {
        appendEnergyBox(
            { x + inset, edgeY },
            { length, thickness },
            z + inset,
            thickness,
            edgeAlpha);
        appendEnergyBox(
            { x + inset, edgeY },
            { length, thickness },
            upperEdge,
            thickness,
            edgeAlpha);
    }
    for (float edgeX : std::array { x + inset, x + farEdge }) {
        appendEnergyBox(
            { edgeX, y + inset },
            { thickness, length },
            z + inset,
            thickness,
            edgeAlpha);
        appendEnergyBox(
            { edgeX, y + inset },
            { thickness, length },
            upperEdge,
            thickness,
            edgeAlpha);
        for (float edgeY : std::array { y + inset, y + farEdge }) {
            appendEnergyBox(
                { edgeX, edgeY },
                { thickness, thickness },
                z + inset,
                length,
                edgeAlpha);
        }
    }

    if (open) return;

    // Center each soft bloom on the intersection of three rails.
    const RenderTexture texture = manifest.findTextureIdByName(
        config::gateParticleTextureName);
    uint32_t cornerIndex = 0;
    const float center = inset + thickness * 0.5f;
    for (float cornerZ : std::array { z + center, z + one - center }) {
        for (float cornerY : std::array { y + center, y + one - center }) {
            for (float cornerX : std::array { x + center, x + one - center }) {
                const float phase = animationTimeSeconds * 2.1f +
                    static_cast<float>(cornerIndex++) * 0.79f;
                const float pulse = 0.88f + 0.12f * std::sin(phase);
                frame.particles.push_back({
                    .position = { cornerX, cornerY, cornerZ },
                    .size = {
                        config::gateCornerParticleSize * pulse,
                        config::gateCornerParticleSize * pulse,
                    },
                    .color = {
                        tint.x,
                        tint.y,
                        tint.z,
                        config::gateCornerParticleOpacity * opacity * pulse,
                    },
                    .emissiveStrength =
                        config::gateCornerParticleEmissiveStrength,
                    .texture = texture,
                    .drawOrder = 1,
                });
            }
        }
    }
}

} // namespace sokoban
