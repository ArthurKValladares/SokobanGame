#pragma once

#include "engine/OverworldMap.hpp"
#include "engine/Rules.hpp"
#include "engine/render/RenderTypes.hpp"

#include <optional>
#include <span>
#include <vector>

namespace sokoban {

// Headless rendering/navigation view of a composed overworld. A settled view
// frames only the active screen while still rendering its 3x3 neighborhood.
// While a player action crosses a seam, that screen-sized view translates
// from the source screen to the destination screen;
// the destination becomes active only after gameplay commits the action.
struct OverworldView {
    OverworldScreenId sourceScreen = 0;
    std::optional<BoardLighting> lighting;
    std::optional<BoardWater> waterLook;
    // Fades from one screen's weather to the next while the view moves
    // between them; everything else here changes once it has arrived.
    std::optional<BoardWeather> weather;
    float weatherStrength = 1.0f;
    // Floating or Grounded, as the active screen says.
    LevelType levelType = LevelType::Floating;
    // And what its islands look like.
    IslandBiome islandBiome = IslandBiome::Woodland;
    std::optional<OverworldScreenId> destinationScreen;
    float transitionProgress = 0.0f;
    RenderFrameData::CameraExtent cameraExtent;
    RenderFrameData::CameraExtent overviewCameraExtent;
    float overviewProgress = 0.0f;
    Vec2 cameraOffset {};
    FrameArray<OverworldScreenId> visibleScreens;
};

struct OverworldFogReveal {
    OverworldScreenId screen = 0;
    Vec2 origin {};
    // Zero begins at the entry tile; one has cleared the entire screen.
    float progress = 0.0f;
};

// Action-admission invariant: every living player must be owned by the same
// authored screen. Dead players do not pin navigation, and an all-dead state
// remains valid so death/undo mechanics keep working.
[[nodiscard]] bool overworldActionStateAllowed(
    const OverworldMap& map, const GameState& state);

[[nodiscard]] OverworldView calculateOverworldView(
    const OverworldMap& map,
    OverworldScreenId activeScreen,
    const GameState& committedState,
    const GameState& projectedState,
    Vec3 primaryPlayerRenderPosition,
    float overviewProgress = 0.0f,
    FrameArena* arena = nullptr);

// Produces bounded participating-media volumes for visible, undiscovered
// screens. A just-discovered screen remains in the result while its radial
// reveal is active, then disappears completely at progress one.
[[nodiscard]] std::vector<RenderFrameData::OverworldFogVolume>
calculateOverworldFogVolumes(
    const OverworldMap& map,
    std::span<const OverworldScreenId> visibleScreens,
    std::span<const OverworldScreenId> discoveredScreens,
    std::optional<OverworldFogReveal> reveal = std::nullopt);

void appendOverworldFogVolumes(
    FrameArray<RenderFrameData::OverworldFogVolume>& volumes,
    const OverworldMap& map,
    std::span<const OverworldScreenId> visibleScreens,
    std::span<const OverworldScreenId> discoveredScreens,
    std::optional<OverworldFogReveal> reveal = std::nullopt);

} // namespace sokoban
