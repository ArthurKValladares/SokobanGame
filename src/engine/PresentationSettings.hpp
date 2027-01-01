#pragma once

#include "engine/BoardLighting.hpp"
#include "engine/BoardWater.hpp"
#include "engine/GraphicsQuality.hpp"
#include "engine/TileType.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <optional>

namespace sokoban {

class AssetManifest;
class MoodLibrary;

// Mutable presentation tuning initialized from focused render configuration.
// Debug UI and future settings screens edit this object; frame
// construction consumes its normalized renderer-facing values.
class PresentationSettings {
public:
    struct Lighting {
        float sunAzimuthDegrees = 0.0f;
        float sunTiltDegrees = 0.0f;
        Vec3 sunColor {};
        float sunIntensity = 0.0f;
        Vec3 ambientColor {};
        float ambientIntensity = 0.0f;
        float specularStrength = 0.0f;
        float modelShadowReceive = 0.0f;
        bool ambientOcclusionEnabled = false;
        float ambientOcclusionStrength = 0.0f;
        RenderFrameData::Lighting::AmbientOcclusion::Debug
            ambientOcclusionDebug =
                RenderFrameData::Lighting::AmbientOcclusion::Debug::Off;
        bool atmosphereEnabled = false;
        Vec3 atmosphereColor {};
        float atmosphereDensity = 0.0f;
        float atmosphereHeightFalloff = 0.0f;
        float atmosphereBaseHeight = 0.0f;
        float atmosphereMaxDistance = 0.0f;
        float atmosphereScatteringStrength = 0.0f;
        float atmosphereAnisotropy = 0.0f;
        // The mist's shape and colour are tunables in IslandMistConfig.hpp;
        // this is only the session's switch.
        bool islandMistEnabled = false;
        // Likewise for the cloud light and CloudLightConfig.hpp.
        bool cloudLightEnabled = false;
        // And for the islands below the board and BackgroundIslandsConfig.hpp.
        bool backgroundIslandsEnabled = false;
        // And for the motes in the air and AmbientMotesConfig.hpp.
        bool ambientMotesEnabled = false;
        // And for the wind in the grass and WindConfig.hpp.
        bool windEnabled = false;
        // And for the light the glowing things throw and
        // EffectLightConfig.hpp.
        bool effectLightsEnabled = false;
        // And for the island's shadow on the clouds and
        // IslandShadowConfig.hpp.
        bool islandShadowEnabled = false;
        bool shadowsEnabled = false;
        float shadowOpacity = 0.0f;
        float shadowBias = 0.0f;
        RenderFrameData::Lighting::Stylization stylization {};
    };

    struct Grid {
        Vec4 color {};
        float lineWidth = 0.0f;
        // Whether painted ground draws the grid as the joints between
        // flagstones; see RenderFrameData::GridOverlay::Seams and
        // GroundSeamConfig.hpp.
        bool seams = false;
    };

    struct Geometry {
        float surfaceEntityHeight = 0.0f;
        float surfaceEntityWidthDepth = 0.0f;
        // Derive exposed sides for the authored, unit-scale ground bodies.
        // A live diagnostic toggle; the editable board and its tops stay intact.
        bool processGroundGeometry = true;
        bool smoothGroundRim = true;
        bool groundChunks = false;
        bool groundChunkMeshoptimizer = true;
        float groundRimWidth = 0.12f;
        float groundRimDepth = 0.10f;
    };

    // What the player lets the expensive features cost. Laid over the tuning
    // above as a frame is described, so that neither overwrites the other.
    struct Quality {
        GraphicsQuality shadows = GraphicsQuality::High;
        GraphicsQuality weather = GraphicsQuality::High;
        GraphicsQuality fog = GraphicsQuality::High;
        bool waterReflections = true;
        bool bloom = true;
        bool backgroundIslands = true;
    };

    PresentationSettings();

    Lighting lighting;
    Grid grid;
    Geometry geometry;
    Quality quality;
    RenderFrameData::OutputTransform outputTransform;
    RenderFrameData::WaterRendering water =
        RenderFrameData::defaultWaterRendering();

    void normalize();
    // Seeds per-tile render scales from the asset manifest's tile visuals.
    void applyTileScales(const AssetManifest& manifest);
    void setTileScale(TileType type, float scale);
    [[nodiscard]] float tileScale(TileType type) const;
    [[nodiscard]] Vec3 sunDirection() const;
    [[nodiscard]] LightingPalette lightingPalette() const;
    [[nodiscard]] RenderFrameData::Lighting renderLighting(
        const std::optional<BoardLighting>& screen = std::nullopt,
        const MoodLibrary* moodLibrary = nullptr) const;
    // A board's weather at the player's quality. Nothing when it is off.
    [[nodiscard]] RenderFrameData::Lighting::Weather renderWeather(
        const std::optional<BoardWeather>& board) const;
    // The session's water with the board's color and clarity, if it has them.
    [[nodiscard]] RenderFrameData::WaterRendering renderWater(
        const std::optional<BoardWater>& board = std::nullopt) const;
    [[nodiscard]] RenderFrameData::GridOverlay renderGridOverlay() const;
    [[nodiscard]] RenderFrameData::OutputTransform renderOutputTransform() const;

private:
    // Defaults come from the asset manifest via applyTileScales at startup.
    std::array<float, tileTypeCount> tileScales_;
};

} // namespace sokoban
