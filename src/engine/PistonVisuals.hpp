#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/RenderTypes.hpp"

#include <algorithm>
#include <optional>

namespace sokoban {

struct PistonModelParts {
    RenderModel base;
    RenderModel rod;
    RenderModel head;
};

[[nodiscard]] inline std::optional<PistonModelParts> pistonModelParts(
    const AssetManifest& manifest, TileType tile)
{
    const bool up = tile == TileType::PistonUp;
    const auto base = manifest.findModelIdByName(up ? "PistonUpBase" : "PistonBase");
    const auto rod = manifest.findModelIdByName(up ? "PistonUpRod" : "PistonRod");
    const auto head = manifest.findModelIdByName(up ? "PistonUpHead" : "PistonHead");
    if (!base || !rod || !head) return std::nullopt;
    return PistonModelParts { *base, *rod, *head };
}

// The source model faces south. Directional tile helpers count clockwise
// from north; model transforms count clockwise from south.
[[nodiscard]] inline uint32_t pistonModelQuarterTurns(TileType tile)
{
    return (tileTypeQuarterTurns(tile).value_or(0) + 2U) % 4U;
}

inline void appendPistonVisual(
    RenderFrameData& frame,
    GridPosition3 cell,
    TileType tile,
    Vec4 color,
    float extension,
    const AssetManifest& manifest)
{
    const uint32_t turns = pistonModelQuarterTurns(tile);
    const auto parts = pistonModelParts(manifest, tile);
    RenderFrameData::Tile base {
        .cell = cell,
        .position = toVec2(cell),
        .color = color,
        .baseElevation = static_cast<float>(cell.z),
        .height = 1.0f,
        .showGrid = false,
        .interactionOutline = true,
        .model = parts ? parts->base : manifest.modelForTile(tile),
        .modelRotationQuarterTurns = turns,
        .effect = RenderSurfaceEffect::PlateEnergy,
    };
    frame.tiles.push_back(base);
    if (!parts) return;

    const float amount = std::clamp(extension, 0.0f, 1.0f);
    constexpr Vec2 directions[] {
        { 0.0f, 1.0f }, { -1.0f, 0.0f },
        { 0.0f, -1.0f }, { 1.0f, 0.0f },
    };
    const bool up = tile == TileType::PistonUp;
    const Vec2 direction = up ? Vec2 {} : directions[turns];
    RenderFrameData::Tile head = base;
    head.position.x += direction.x * amount;
    head.position.y += direction.y * amount;
    if (up) head.baseElevation += amount;
    head.model = parts->head;
    // Every piece addresses the fixed base when hovered or inspected.
    head.showGrid = false;
    frame.tiles.push_back(head);

    RenderFrameData::Tile rod = base;
    rod.model = parts->rod;
    rod.pickable = false;
    rod.affectsCameraFit = false;
    rod.modelTransform = RenderFrameData::ModelTransform {
        .translation = {
            static_cast<float>(cell.x) + 0.5f + direction.x * 0.06f,
            static_cast<float>(cell.y) + 0.5f + direction.y * 0.06f,
            static_cast<float>(cell.z) + (up ? 0.5f : 0.0f),
        },
        .rotationRadians = { 0.0f, 0.0f, static_cast<float>(turns) * halfPi },
        .scale = up ? Vec3 { 1.0f, 1.0f, 0.30f + amount } : Vec3 { 1.0f, 0.30f + amount, 1.0f },
        .pivot = { 0.5f, up ? 0.5f : 0.0f, 0.0f },
    };
    frame.tiles.push_back(rod);
}

} // namespace sokoban
