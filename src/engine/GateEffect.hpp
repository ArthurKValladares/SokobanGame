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

// A box of a gate's light.
inline void appendGateBox(RenderFrameData& frame, const Puzzle::Gate& gate, Vec3 color, float alpha,
    Vec3 corner, Vec3 size, RenderSurfaceEffect effect = RenderSurfaceEffect::GateEnergy)
{
    frame.tiles.push_back({
        .cell = gate.cell,
        .position = { corner.x, corner.y },
        .size = { size.x, size.y },
        .color = { color.x, color.y, color.z, alpha },
        .baseElevation = corner.z,
        .height = size.z,
        .pickable = false,
        .showGrid = false,
        .affectsCameraFit = false,
        .effect = effect,
    });
}

// Four rails round the inside of a gate's cell, `thickness` high, from `z` up.
inline void appendGateRing(RenderFrameData& frame, const Puzzle::Gate& gate, Vec3 color, float alpha,
    float z, float thickness)
{
    constexpr float inset = config::gateEnergyInset;
    const Vec3 corner = toVec3(gate.cell);
    const float length = 1.0f - inset * 2.0f;
    const float farEdge = 1.0f - inset - thickness;
    for (const float edge : std::array { inset, farEdge }) {
        appendGateBox(frame, gate, color, alpha, { corner.x + inset, corner.y + edge, z },
            { length, thickness, thickness });
        appendGateBox(frame, gate, color, alpha, { corner.x + edge, corner.y + inset, z },
            { thickness, length, thickness });
    }
}

// Its four posts.
inline void appendGatePosts(RenderFrameData& frame, const Puzzle::Gate& gate, Vec3 color, float alpha,
    float height, float thickness)
{
    constexpr float inset = config::gateEnergyInset;
    const Vec3 corner = toVec3(gate.cell);
    const float farEdge = 1.0f - inset - thickness;
    for (const float x : std::array { inset, farEdge }) {
        for (const float y : std::array { inset, farEdge }) {
            appendGateBox(frame, gate, color, alpha, corner + Vec3 { x, y, inset },
                { thickness, thickness, height });
        }
    }
}

// A gate that takes up what is in its cell, part of the way out of the floor.
// A solid block of light comes up under a bright lid, inside the faint frame
// of where it ends, and a ring runs ahead of it the way it pushes.
inline void appendRisingGate(RenderFrameData& frame, const Puzzle::Gate& gate, const AssetManifest& manifest,
    float risen, float animationTimeSeconds, float openFrame)
{
    constexpr float inset = config::gateEnergyInset;
    constexpr float length = 1.0f - inset * 2.0f;
    const Vec3 corner = toVec3(gate.cell);
    const Vec3 tint = gate.color;
    const float height = std::max(length * risen, 0.01f);
    // The block first: EffectLights follows the gate by the first box.
    appendGateBox(frame, gate, tint, config::gateEnergyShellAlpha * config::gateRisingShellStrength,
        corner + Vec3 { inset, inset, inset }, { length, length, height });

    const float thin = config::gateOpenFrameThickness;
    const float outline = config::gateEnergyEdgeAlpha * std::max(openFrame, 0.2f);
    appendGateRing(frame, gate, tint, outline, corner.z + inset, thin);
    appendGateRing(frame, gate, tint, outline, corner.z + 1.0f - inset - thin, thin);
    appendGatePosts(frame, gate, tint, outline, length, thin);

    const float thick = config::gateRisingEdgeThickness;
    const float lid = corner.z + inset + height;
    appendGatePosts(frame, gate, tint, config::gateEnergyEdgeAlpha, height, config::gateEnergyEdgeThickness);
    appendGateRing(frame, gate, tint, 1.0f, std::max(lid - thick, corner.z + inset), thick);
    // Fastest at first, and gone when the lid gets there.
    const float ahead = 1.0f - (1.0f - risen) * (1.0f - risen);
    appendGateRing(frame, gate, tint, 0.8f * (1.0f - risen),
        lid + config::gateRisingRingLead * ahead, config::gateEnergyEdgeThickness);

    const RenderTexture texture = manifest.findTextureIdByName(config::gateParticleTextureName);
    const float center = inset + thick * 0.5f;
    for (const float x : std::array { center, 1.0f - center }) {
        for (const float y : std::array { center, 1.0f - center }) {
            const float pulse = 0.92f + 0.08f * std::sin(animationTimeSeconds * 9.0f + x * 3.0f + y * 5.0f);
            const float size = config::gateCornerParticleSize * 1.5f * pulse;
            frame.particles.push_back({
                .position = Vec3 { corner.x + x, corner.y + y, lid - thick * 0.5f },
                .size = { size, size },
                .color = { tint.x, tint.y, tint.z, config::gateCornerParticleOpacity * pulse },
                .emissiveStrength = config::gateCornerParticleEmissiveStrength,
                .texture = texture,
                .drawOrder = 1,
            });
        }
    }
}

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

    // One shell, with the walkable lid flush with its neighbours. EffectLights
    // reads the first box's alpha to follow the gate as it opens.
    constexpr float one = 1.0f;
    constexpr float inset = config::gateEnergyInset;
    constexpr float length = one - inset * 2.0f;
    if (!open) {
        appendGateBox(frame, gate, tint,
            opacity * (gate.enemyGate ? config::enemyGateEnergyShellAlpha : config::gateEnergyShellAlpha),
            { x + inset, y + inset, z + inset }, { length, length, length },
            gate.enemyGate ? RenderSurfaceEffect::EnemyGateEnergy : RenderSurfaceEffect::GateEnergy);
    }

    // An open gate's frame is thinner, so it does not look like a shut one.
    const float thickness = std::lerp(openFrame > 0.0f ? config::gateOpenFrameThickness
        : config::gateEnergyEdgeThickness, config::gateEnergyEdgeThickness, opacity);
    const float edgeAlpha = config::gateEnergyEdgeAlpha * frameOpacity;
    appendGateRing(frame, gate, tint, edgeAlpha, z + inset, thickness);
    appendGateRing(frame, gate, tint, edgeAlpha, z + one - inset - thickness, thickness);
    appendGatePosts(frame, gate, tint, edgeAlpha, length, thickness);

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
