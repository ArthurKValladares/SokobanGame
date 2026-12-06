#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/TileTypes.hpp"

#include <array>
#include <string_view>

namespace sokoban {

// These alternate materials share exactly the tile model's geometry and
// source-scale coordinates, so activation changes neither picking nor pose.
inline RenderModel gemReceiverModel(const AssetManifest& manifest, bool active)
{
    return active
        ? manifest.findModelIdByName("GemReceiverActive").value_or(
              manifest.modelForTile(TileType::GemReceiver))
        : manifest.modelForTile(TileType::GemReceiver);
}

inline RenderModel beamEmitterModel(
    const AssetManifest& manifest, TileType tile, bool powered)
{
    constexpr std::array<std::string_view, 6> unpoweredModels {
        "BeamEmitterGreenOff", "BeamEmitterOrangeOff", "BeamEmitterPinkOff",
        "BeamEmitterBlueOff", "BeamEmitterYellowOff", "BeamEmitterRedOff",
    };
    const auto color = beamColorForTile(tile);
    if (!powered && color) {
        return manifest.findModelIdByName(unpoweredModels[static_cast<std::size_t>(*color)])
            .value_or(manifest.modelForTile(tile));
    }
    return manifest.modelForTile(tile);
}

} // namespace sokoban
