#pragma once

#include "engine/AssetManifest.hpp"

#include <string_view>

namespace sokoban {

namespace config {
inline constexpr std::string_view robotDriveAnimationName = "RobotDrive";
// The authored clip uses distance as its clock: one second is one tile of
// tread travel, with a seamless two-tile circulation period.
inline constexpr float robotDriveClipSecondsPerTile = 1.0f;
} // namespace config

// Small headless fixtures may use a static robot model, which has none.
[[nodiscard]] inline RenderAnimation robotDriveAnimation(const AssetManifest& manifest)
{
    return manifest.findAnimationIdByName(config::robotDriveAnimationName);
}

} // namespace sokoban
