#pragma once

#include "engine/BoardWeather.hpp"
#include "engine/FrameArray.hpp"
#include "engine/GroundBlendMask.hpp"
#include "engine/GroundBody.hpp"
#include "engine/Math.hpp"
#include "engine/PuzzleId.hpp"
#include "engine/TileType.hpp"
#include "engine/render/BackgroundIslands.hpp"
#include "engine/render/GroundSplatNames.hpp"
#include "engine/render/NineSlice.hpp"
#include "engine/render/RenderHandles.hpp"
#include "engine/render/Tonemap.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace sokoban {

struct ProcessedGroundArtifact;
struct GroundChunkGeometry;

enum class RenderViewMode : uint8_t {
    TopDown2D,
    Isometric3D,
};

enum class RenderSurfaceEffect : uint8_t {
    Standard,
    MirrorEnergy,
    // Persistent energy barriers share the animated emissive shader with
    // mirror projections, but remain part of the normal world pass.
    GateEnergy,
    EnemyGateEnergy,
    // A slightly enlarged copy of a linked object's own model, shaded as a
    // translucent animated wisp in that link group's color.
    LinkedObjectAura,
    // Ground tops blend four ground textures through an RGBA splat map; see
    // shaders/ground_splat.frag.glsl.
    GroundSplat,
    // Authored plates keep their neutral housing while linked-color emissive
    // surfaces carry an object-anchored animated energy pattern.
    PlateEnergy,
    // Upright oval doorway with animated luminous rings and a dark center.
    PortalEnergy,
    // Diffuse light extending along the doorway's facing axis. Shares the
    // portal shader, with an explicit mode independent of quad orientation.
    PortalBeam,
    // The ground that a bard's song reaches, the sheet of music that stands
    // round it, and the light that hangs from its border where the ground
    // drops. All are drawn by shaders/song_area.frag.glsl.
    SongCarpet,
    SongSheet,
    SongVeil,
};

enum class WaterShorelineEdge : uint8_t {
    NegativeY = 1U << 0,
    PositiveX = 1U << 1,
    PositiveY = 1U << 2,
    NegativeX = 1U << 3,
};

enum class WaterShorelineCorner : uint8_t {
    NegativeXNegativeY = 1U << 4,
    PositiveXNegativeY = 1U << 5,
    PositiveXPositiveY = 1U << 6,
    NegativeXPositiveY = 1U << 7,
};

[[nodiscard]] constexpr uint32_t waterShorelineBit(
    WaterShorelineEdge edge)
{
    return static_cast<uint32_t>(edge);
}

[[nodiscard]] constexpr uint32_t waterShorelineBit(
    WaterShorelineCorner corner)
{
    return static_cast<uint32_t>(corner);
}

// Visible rock-body sides in authored tile coordinates: north (-Y), east
// (+X), south (+Y), west (-X). Ground tops and bottoms are always retained.
inline constexpr uint8_t groundNorthSide = 1U << 0;
inline constexpr uint8_t groundEastSide = 1U << 1;
inline constexpr uint8_t groundSouthSide = 1U << 2;
inline constexpr uint8_t groundWestSide = 1U << 3;
inline constexpr uint8_t groundAllSides = 0x0f;
inline constexpr uint8_t groundNorthWestCorner = 1;
inline constexpr uint8_t groundNorthEastCorner = 2;
inline constexpr uint8_t groundSouthEastCorner = 4;
inline constexpr uint8_t groundSouthWestCorner = 8;

// Textures blended on splatted ground tops. Unset ids fall back to the flat
// tile color, so a manifest without these entries still renders. The optional
// wall material is sampled only across processed ground rims.
struct GroundSplatTextures {
    RenderTexture base = noTexture;
    RenderTexture detail = noTexture;
    RenderTexture splatMap = noTexture;
    RenderTexture baseNormal = noTexture;
    RenderTexture detailNormal = noTexture;
    RenderTexture baseOrm = noTexture;
    RenderTexture detailOrm = noTexture;
    RenderTexture rimWall = noTexture;
    RenderTexture rimWallNormal = noTexture;
    RenderTexture rimWallOrm = noTexture;
    RenderTexture texture2 = noTexture;
    RenderTexture texture3 = noTexture;
    RenderTexture texture2Normal = noTexture;
    RenderTexture texture3Normal = noTexture;
    RenderTexture texture2Orm = noTexture;
    RenderTexture texture3Orm = noTexture;
    // The baked body under the paint. Classic keeps the modelled kits.
    RenderTexture rock = noTexture;
    RenderTexture rockNormal = noTexture;
    RenderTexture rockOrm = noTexture;
    RenderTexture rockHeight = noTexture;
    GroundBodySet body = GroundBodySet::Classic;
    Vec3 rockColor = defaultGroundRockColor;
    friend constexpr bool operator==(GroundSplatTextures, GroundSplatTextures) = default;

    [[nodiscard]] constexpr std::array<RenderTexture, 20> sampledTextures() const
    {
        return { base, detail, splatMap, baseNormal, detailNormal, baseOrm, detailOrm,
            rimWall, rimWallNormal, rimWallOrm, texture2, texture3,
            texture2Normal, texture3Normal, texture2Orm, texture3Orm,
            rock, rockNormal, rockOrm, rockHeight };
    }

    [[nodiscard]] constexpr bool valid() const
    {
        return !base.isNone() && !detail.isNone() && !splatMap.isNone();
    }

    // A manifest without the set's textures falls back to the modelled kits.
    [[nodiscard]] constexpr bool hasBody() const
    {
        return body != GroundBodySet::Classic && !rock.isNone() && valid();
    }
};

// The texture called `name` with `suffix` after it, or none. Terrain data maps
// follow their albedo's manifest name: FooNormal, FooOrm. The stack buffer
// keeps this on the allocation-free frame-building path.
template <typename FindTextureByName>
[[nodiscard]] RenderTexture findSuffixedTexture(
    FindTextureByName& findTextureByName, std::string_view name, std::string_view suffix)
{
    std::array<char, 256> joined;
    if (name.empty() || name.size() + suffix.size() > joined.size()) return noTexture;
    const auto end = std::ranges::copy(suffix, std::ranges::copy(name, joined.begin()).out).out;
    return findTextureByName(std::string_view(joined.data(), static_cast<std::size_t>(end - joined.begin())));
}

// The same paint over another rock.
template <typename FindTextureByName>
[[nodiscard]] GroundSplatTextures withGroundRock(
    GroundSplatTextures textures, FindTextureByName findTextureByName, const GroundRock& rock)
{
    const std::string_view name = groundBodyTextureNames[static_cast<std::size_t>(rock.body)];
    const auto map = [&](std::string_view suffix) {
        return findSuffixedTexture(findTextureByName, name, suffix);
    };
    textures.rock = map("");
    textures.rockNormal = map("Normal");
    textures.rockOrm = map("Orm");
    textures.rockHeight = map("Height");
    textures.body = rock.body;
    textures.rockColor = rock.color;
    return textures;
}

// Resolves a paint's textures and their data maps in one place for default
// layers and editor assignments.
template <typename FindTextureByName>
[[nodiscard]] GroundSplatTextures groundSplatTexturesForMaterials(
    FindTextureByName findTextureByName,
    std::string_view baseName,
    std::string_view detailName,
    RenderTexture splatMap,
    std::string_view texture2Name = {},
    std::string_view texture3Name = {},
    GroundBodySet body = GroundBodySet::Classic,
    Vec3 rockColor = defaultGroundRockColor)
{
    if (texture2Name.empty()) texture2Name = groundSplatTexture2Name;
    if (texture3Name.empty()) texture3Name = groundSplatTexture3Name;
    const auto dataMap = [&](std::string_view name, std::string_view suffix) {
        return findSuffixedTexture(findTextureByName, name, suffix);
    };
    return withGroundRock({
        .base = findTextureByName(baseName),
        .detail = findTextureByName(detailName),
        .splatMap = splatMap,
        .baseNormal = dataMap(baseName, "Normal"),
        .detailNormal = dataMap(detailName, "Normal"),
        .baseOrm = dataMap(baseName, "Orm"),
        .detailOrm = dataMap(detailName, "Orm"),
        .rimWall = findTextureByName(groundRockSideTextureName),
        .rimWallNormal = dataMap(groundRockSideTextureName, "Normal"),
        .rimWallOrm = dataMap(groundRockSideTextureName, "Orm"),
        .texture2 = findTextureByName(texture2Name),
        .texture3 = findTextureByName(texture3Name),
        .texture2Normal = dataMap(texture2Name, "Normal"),
        .texture3Normal = dataMap(texture3Name, "Normal"),
        .texture2Orm = dataMap(texture2Name, "Orm"),
        .texture3Orm = dataMap(texture3Name, "Orm"),
    }, findTextureByName, { body, rockColor });
}

// Single definition of "which textures does splatted ground sample", shared by
// the frame builder and the requirement planner so the two cannot disagree
// about which screen's map to use. The default paint takes the map called
// `mapName`, or the shared one where the manifest has none by that name.
// `findTextureByName` takes a name and returns a RenderTexture (`noTexture`
// when the manifest has no such entry); it is a template so this header stays
// independent of AssetManifest.
template <typename FindTextureByName>
[[nodiscard]] GroundSplatTextures defaultGroundSplatTextures(
    FindTextureByName findTextureByName, std::string_view mapName)
{
    RenderTexture map = mapName.empty() ? noTexture : findTextureByName(mapName);
    if (map.isNone()) map = findTextureByName(groundSplatMapTextureName);
    return groundSplatTexturesForMaterials(findTextureByName,
        groundSplatBaseTextureName, groundSplatDetailTextureName, map);
}

template <typename FindTextureByName>
[[nodiscard]] GroundSplatTextures groundSplatTexturesForPuzzle(
    FindTextureByName findTextureByName, std::optional<PuzzleId> location)
{
    char name[64] {};
    if (location) std::snprintf(name, sizeof(name), "GroundSplatMapPuzzle%d", location->value);
    return defaultGroundSplatTextures(findTextureByName, name);
}

template <typename FindTextureByName>
[[nodiscard]] GroundSplatTextures groundSplatTexturesForOverworldScreen(
    FindTextureByName findTextureByName, uint32_t screenId)
{
    char name[64] {};
    std::snprintf(name, sizeof(name), "GroundSplatMapOverworld%u", screenId);
    return defaultGroundSplatTextures(findTextureByName, name);
}

struct RenderFrameData {
    static constexpr std::size_t tileCapacity = 16384;
    static constexpr std::size_t waterSurfaceCapacity = 8192;
    static constexpr std::size_t isoFaceCapacity = 65536;
    static constexpr std::size_t particleCapacity = 8192;
    static constexpr std::size_t flameVolumeCapacity = 512;
    // One volume per visible overworld screen in the degenerate one-cell
    // layout. Matching tileCapacity keeps overview fog complete whenever the
    // composed map itself still fits in a render frame.
    static constexpr std::size_t overworldFogVolumeCapacity = tileCapacity;
    static constexpr std::size_t groundSplatRegionCapacity = 18;
    static constexpr std::size_t pointLightCapacity = 8;
    static constexpr std::size_t waterRippleCapacity = 16;
    static constexpr std::size_t rockScratchCapacity = 256;
    enum class EditorDecorationHighlight : uint8_t {
        None,
        Hovered,
        Selected,
    };

    struct CameraExtent {
        int32_t originX = 0;
        int32_t originY = 0;
        int32_t originZ = 0;
        uint32_t width = 1;
        uint32_t height = 1;
        uint32_t depth = 1;
        // Grows the framed width and height around their middle, for a zoom
        // finer than one cell (see BoardZoom).
        float scale = 1.0f;
    };

    struct WaterGridBounds {
        int32_t originX = 0;
        int32_t originY = 0;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    struct GroundSplatRegion {
        GridPosition origin {};
        uint32_t width = 0;
        uint32_t height = 0;
        GroundSplatTextures textures;

        [[nodiscard]] bool contains(GridPosition3 cell) const
        {
            return inRectangle(cell, origin, width, height);
        }
    };

    struct OverworldFogVolume {
        // The horizontal bounds include the outside feather. Full density
        // begins edgeFadeDistance inside them, at the screen rectangle.
        Vec3 minimum {};
        Vec3 maximum {};
        // A negative radius means the screen is wholly undiscovered. During
        // first entry, density fades to zero inside this world-space circle.
        Vec2 revealOrigin {};
        float revealRadius = -1.0f;
        float revealFeather = 0.0f;

        friend constexpr bool operator==(
            const OverworldFogVolume&,
            const OverworldFogVolume&) = default;
    };

    struct DirectionalLight {
        Vec3 direction { 0.0f, 0.0f, 1.0f };
        Vec3 color { 1.0f, 1.0f, 1.0f };
        float intensity = 1.0f;
    };

    struct AmbientLight {
        Vec3 color {};
        float intensity = 0.0f;
    };

    struct PointLight {
        Vec3 position {};
        Vec3 color { 1.0f, 1.0f, 1.0f };
        float intensity = 0.0f;
        float range = 1.0f;
        bool castsShadows = true;
        // Minimum receiver offset in world units; point-shadow shaders add a
        // slope-scaled component for grazing surfaces.
        float shadowBias = 0.01f;
        float shadowOpacity = 1.0f;
        // A decoration-mounted light must not shadow itself. This is a
        // frame-local tile index so the same mesh can still cast into the
        // sun and every other point light's shadow map.
        std::optional<std::size_t> emitterTileIndex;

        [[nodiscard]] bool excludesShadowCaster(
            std::size_t tileIndex) const
        {
            return emitterTileIndex && *emitterTileIndex == tileIndex;
        }
    };

    struct Lighting {
        struct Shadows {
            bool enabled = false;
            float opacity = 0.0f;
            float bias = 0.0f;
            // Whether the point lights that ask for shadows get them.
            bool pointLights = true;
        };

        struct AmbientOcclusion {
            // What the composite draws instead of the shaded scene.
            //
            // AmbientMask exists because V7's first half gave the scene
            // target's alpha a meaning - the share of a pixel's light that
            // came from the ambient term - that is invisible in the finished
            // image. A wrong mask does not look like a bug; it looks like
            // someone tuned the occlusion differently. This is the one click
            // that separates the two.
            enum class Debug : uint8_t {
                Off,
                Occlusion,
                AmbientMask,
            };

            bool enabled = false;
            float strength = 0.0f;
            Debug debug = Debug::Off;
        };

        struct Atmosphere {
            bool enabled = false;
            Vec3 color { 1.0f, 1.0f, 1.0f };
            // Extinction per world unit. The composite integrates this along
            // each camera ray up to maxDistance.
            float density = 0.0f;
            float heightFalloff = 0.0f;
            float baseHeight = 0.0f;
            float maxDistance = 0.0f;
            float scatteringStrength = 0.0f;
            // Henyey-Greenstein asymmetry: positive values emphasize shafts
            // while looking toward a light.
            float anisotropy = 0.0f;
        };

        // A second, bounded medium below and around the part of the board
        // the camera frames, so the sun has something to draw shafts in
        // beside the island and under it. The renderer places its box
        // itself, from framedBoardArea and islandMistBounds. Off by default,
        // so studio and test frames that build their own lighting never
        // receive it.
        struct IslandMist {
            bool enabled = false;
            // Scattering albedo, lit by the sun, the ambient fill and any
            // point lights like the atmosphere above.
            Vec3 color { 1.0f, 1.0f, 1.0f };
            // Extinction per world unit at topHeight, measured straight down.
            float density = 0.0f;
            float scatteringStrength = 0.0f;
            float anisotropy = 0.0f;
            // The share of the ambient fill the mist picks up. Below one,
            // shadowed mist is darker and the lit shafts stand out from it.
            float ambientStrength = 1.0f;
            // The layer hangs from topHeight and is marched `depth` units
            // down, thinning by e every 1 / depthFalloff units. It fades out
            // sideways over `reach` units outside the framed rectangle.
            float topHeight = 0.0f;
            float depth = 0.0f;
            float depthFalloff = 0.0f;
            float reach = 0.0f;
            // How far the edge of the sun's shadow spreads in the mist for
            // each world unit under topHeight: crisp against the island,
            // soft far below it.
            float shadowSoftening = 0.0f;
            // World-space noise: per-unit frequency, relative strength, and
            // drift in noise units per second. The colour field changes
            // value only, never hue.
            float noiseScale = 0.0f;
            float noiseStrength = 0.0f;
            float noiseSpeed = 0.0f;
            float colorNoiseScale = 0.0f;
            float colorNoiseStrength = 0.0f;
            float colorNoiseSpeed = 0.0f;
            uint32_t sampleCount = 0;
        };

        // The sun broken up by the clouds the sky draws. It gets through
        // where the picture shows a way through all three banks and is
        // dimmed where a cloud stands behind, on surfaces and in media
        // alike, so the pools on a board and the shafts in the island mist
        // keep the clouds' outlines and drift with them. Off by default,
        // like the mist. The renderer draws the clouds' openings into a
        // map once a frame, CloudLight.glsl reads it, and cloudLightLanes
        // in SceneDrawLanes.hpp packs the rest for the frame. The shapes
        // and the motion are the sky's, in SkyCloudLayer.glsl: nothing
        // here can move them.
        struct CloudLight {
            bool enabled = false;
            // How much of the sun a cloud takes away, on a surface and in
            // the air. The fog of war is dense enough to read as a surface
            // and uses the first.
            float surfaceStrength = 0.0f;
            float mediumStrength = 0.0f;
            // How much brighter the air glows inside a gap, so that breaking
            // the light up does not dim the mist as a whole. Surfaces, and
            // the fog of war with them, are never lifted.
            float mediumGain = 1.0f;
            // The share of a gap's light the air keeps far from any cloud.
            // Beside a cloud it keeps all of it, so below one the shafts
            // stand out along the clouds' edges; at one a gap glows evenly.
            // Surfaces take a gap whole.
            float mediumOpenSky = 1.0f;
        };

        // The level's weather (WeatherLook.hpp). None by default, so studio
        // and test frames have clear air.
        struct Weather {
            std::optional<BoardWeather> board;
            // How much of it blows while one weather makes way for another.
            float strength = 1.0f;
            // Whether the view travels over a larger world as it plays.
            bool roaming = false;
            // The player's quality: steps along a ray of the air, the share
            // of the particles drawn, and whether those have shadows.
            uint32_t airSteps = 30;
            float particleShare = 1.0f;
            bool particleShadows = true;
        };

        struct Stylization {
            // Neutral defaults keep standalone and studio frames unchanged.
            float diffuseSoftness = 0.0f;
            float normalDetail = 1.0f;
            float roughnessFloor = 0.0f;
        };

        DirectionalLight sun {};
        AmbientLight ambient {};
        // The painted sky has its own original key light. Authored screens
        // shade the cloud banks with the board's sun and tint the sky by mood.
        Vec3 skySunDirection { -0.55f, -0.45f, 0.70f };
        Vec3 skyTint { 1.0f, 1.0f, 1.0f };
        std::array<PointLight, pointLightCapacity> pointLights {};
        std::size_t pointLightCount = 0;
        Shadows shadows {};
        AmbientOcclusion ambientOcclusion {};
        Atmosphere atmosphere {};
        // Strength of the low volumetric layer over the board, from clear to dense.
        float groundFog = 0.0f;
        // The share of the samples the air, mist and ground fog are marched
        // in. Fewer are coarser, not thinner.
        float fogDetail = 1.0f;
        Vec3 groundFogColor = atmosphere.color;
        IslandMist islandMist {};
        CloudLight cloudLight {};
        Weather weather {};
        // Islands far below the board as scenery, with the mist that gathers
        // round them (BackgroundIslands.hpp). Off by default like the cloud
        // light, and drawn only in a frame that draws the sky. The values
        // are tunables in BackgroundIslandsConfig.hpp.
        struct BackgroundIslands {
            bool enabled = false;
            BackgroundIslandSettings placement {};
            // How far a loose rock drifts, in tiles.
            float rockDrift = 0.0f;
            // Haze for each tile an island lies below the board, and how far
            // its colour follows the sky behind.
            float haze = 0.0f;
            float hazeToSky = 0.0f;
            float mistOpacity = 0.0f;
            float mistGather = 0.0f;
            // How strongly the grain of each material is drawn over an
            // island's paint: 0 leaves the paint plain.
            float surfaceDetail = 0.0f;
            // How much the water of a waterfall hides of what is behind it:
            // 1 as designed, 0 draws none.
            float waterfallOpacity = 0.0f;
        };
        BackgroundIslands backgroundIslands {};

        // The wind that sways grass and foliage: every vertex a model marks
        // with a _WIND weight leans downwind as gusts pass over it. Off
        // unless asked for, like the cloud light. The gusts travel the way
        // the wind blows, one every gustLength world units, at gustSpeed
        // world units a second.
        struct Wind {
            bool enabled = false;
            // Unit vector the wind blows toward.
            Vec2 direction { 1.0f, 0.0f };
            // How far a tip moves in a full gust, in world units.
            float swayAmplitude = 0.0f;
            float gustLength = 1.0f;
            float gustSpeed = 0.0f;
            // The quick sideways flutter's share of the sway.
            float flutter = 0.0f;
        };
        Wind wind {};

        // The island's shadow on the sea of cloud under it: a soft dark
        // patch on the sky's nearest bank, down-sun of the board, in the
        // shape of what the frame's tiles hide of the sun. Off unless asked
        // for, like the cloud light. islandShadowLanes in IslandShadow.hpp
        // works the shape out and sky_clouds.frag.glsl draws it.
        struct IslandShadow {
            bool enabled = false;
            // How much of its light the nearest bank loses where the shadow
            // is whole, and the share of that the banks and the air under
            // it lose.
            float strength = 0.0f;
            float below = 0.0f;
            // How far under height zero the plane lies that the shadow is
            // drawn on. The nearest bank's own depth puts the shadow where
            // the sun does, which no camera of the game's sees.
            float drop = 0.0f;
            // The width of the shadow's soft edge, in world units.
            float softness = 1.0f;
        };
        IslandShadow islandShadow {};
        float specularStrength = 0.0f;
        float modelShadowReceive = 0.0f;
        Stylization stylization {};
    };

    struct ModelTransform {
        Vec3 translation {};
        Vec3 rotationRadians {};
        Vec3 scale { 1.0f, 1.0f, 1.0f };
        // Decoration placement uses a bottom-centre pivot. Keeping it in the
        // transform makes this affine path reusable for other authored model
        // instances without changing mesh data.
        Vec3 pivot { 0.5f, 0.5f, 0.0f };

        friend constexpr bool operator==(
            const ModelTransform&,
            const ModelTransform&) = default;
    };

    struct Tile {
        GridPosition3 cell {};
        Vec2 position {};
        Vec2 size { 1.0f, 1.0f };
        Vec4 color {};
        float baseElevation = 0.0f;
        float height = 0.0f;
        // A source-scale model can use a thin editor hit volume without
        // compressing its authored geometry through the model transform.
        std::optional<float> pickHeight;
        bool blurBehind = false;
        bool pickOnly = false;
        bool pickable = true;
        bool pickOutsideBoard = false;
        bool portalAperture = false;
        bool showGrid = true;
        bool isEditorPreview = false;
        // Draws this piece with the resize tint in color, using its alpha for blending.
        bool isResizePreview = false;
        bool affectsCameraFit = true;
        // A thin silhouette identifies functional gameplay pieces. Authored
        // decorations keep this false even when they reuse a gameplay model.
        bool interactionOutline = false;
        // Most of this piece is inside solid rock or a wall, which hides it
        // although its box reaches as near to the camera as the rock does.
        bool insideTerrain = false;
        // Faceted translucent meshes need a depth mask and a continuous hull.
        bool facetedInteractionOutline = false;
        // A pick-only volume may supply the silhouette of procedural faces
        // without adding color geometry, picking, shadows or camera bounds.
        bool interactionOutlineOnly = false;
        // Identifies the actor an in-world UI prompt should follow. This is
        // deliberately presentation data: overlays must anchor to the same
        // prepared tile that is rendered, not to a live gameplay cell.
        bool isPrimaryPlayer = false;
        RenderModel model = cubeModel;
        RenderAnimation animation = noAnimation;
        RenderAnimation animationFallback = noAnimation;
        // Stable presentation identity for independently posed skinned
        // actors. Zero means the model has no persistent animated instance.
        uint64_t animationInstanceId = 0;
        // Stable presentation identity for retained renderable metadata.
        // Dynamic entities set this even when they are not animated. Zero
        // lets scene preparation fall back to the authored cell/model slot.
        uint64_t renderableId = 0;
        // An impacted actor is restored over the fire after translucent
        // effects, while the board's opaque depth still occludes it.
        bool flameForeground = false;
        bool animationLoops = true;
        // False requests a hard clip transition for semantic discontinuities
        // such as reviving during undo. The actor identity and GPU resources
        // stay stable while stale crossfade source poses are discarded.
        bool animationCrossfades = true;
        float animationTimeSeconds = 0.0f;
        // A non-looping clip can transition to a differently tuned use. Keep
        // its clock independent so changing the one-shot speed does not also
        // change the fallback pose's playback rate.
        float animationFallbackTimeSeconds = 0.0f;
        float beltScrollOffset = 0.0f;
        uint32_t modelRotationQuarterTurns = 0;
        float modelRotationOffsetRadians = 0.0f;
        std::optional<ModelTransform> modelTransform;
        RenderSurfaceEffect effect = RenderSurfaceEffect::Standard;
        std::optional<uint32_t> editorDecorationIndex;
        EditorDecorationHighlight editorDecorationHighlight =
            EditorDecorationHighlight::None;
        // Per-tile authored material. Empty preserves the legacy screen fallback.
        std::optional<GroundSplatTextures> groundSplat;
        // Laid over the model's own shading by the standard model shader: how
        // far its surface is taken toward this color, and how much of it has
        // turned into light that burns away and shows what is behind.
        Vec3 overlayColor {};
        float overlayTint = 0.0f;
        float ether = 0.0f;
        // A mirror ghost that is seen through whatever stands before it.
        bool seenThroughWalls = false;
        // One-based entry in the frame's paintedGroundMasks. Zero uses the manifest mask.
        uint32_t paintedGroundMask = 0;
        GridPosition groundSplatOrigin {};
        uint32_t groundRockVariant = 0;
        // A tile of ground or a wall, whichever way it is drawn.
        bool terrain = false;
        // Native ground bodies contain the exposed rock sides. Their authored
        // broad chamfer and flat cap use a serialized native surface lookup;
        // loaded meshes need no deformation or generated side-index variants.
        bool groundModule = false;
        uint8_t groundModuleSideMask = groundAllSides;
        uint8_t groundModuleConcaveCorners = 0;
        // Square authored bodies and caps close contacts with higher layers.
        bool groundModuleSquare = false;
        // Only unsupported cells use native jagged undersides. Support is
        // resolved from the actual world/document, independently of visibility.
        bool groundModuleSupported = false;
        bool groundModuleBottom = false;
        // The board has rock on a lower layer than this. A jagged underside
        // would then hang over that rock and look like a longer wall, so such
        // a cell ends level, whatever is right under it.
        bool groundAboveLowest = false;
        // Drawn as a baked, displaced body instead of a kit model. Such a
        // cell keeps its underside and exposed sides in the fields above and
        // clears groundModule and cliffWall. Neighbours use the bits of
        // groundBodyNeighborOffsets.
        bool groundBody = false;
        bool groundBodyCliff = false;
        bool groundBodyCapped = true;
        // Ground and cliff of the same rock share a vertical join.
        bool groundBodyBlendBelow = false;
        uint8_t groundBodyNeighbors = 0;
        // Neighbours of another rock. The edge shared with one stays flush.
        uint8_t groundBodyMet = 0;
        // Sides where a block stands a layer lower, right in front of this
        // cell's underside. The gap between the two shows from above.
        uint8_t groundBodyAbutted = 0;
        bool cliffWall = false;
        uint32_t cliffWallVariant = 0;
        // Actual selected body exposure, in world N/E/S/W order. The native
        // tapered upper boundary uses it to shape the renderer-owned cap.
        uint8_t cliffWallSideMask = groundAllSides;
        // Hedge and sandstone walls join their same-height neighbours of the
        // same family into one continuous body.
        JoinedWall joinedWall = JoinedWall::None;
        uint32_t joinedWallVariant = 0;
        // Modelled rock bodies omit the top: keep its paint/color quad even
        // when the editor temporarily shows assignment colors instead of splats.
        bool groundTop = false;
        uint8_t groundSideMask = groundAllSides;
        // Candidate occluders in north/east/south/west order. The resource
        // layer restores a side until the neighbor's mesh is validated and
        // resident, including after streaming failures or residency eviction.
        std::array<RenderModel, 4> groundSideNeighbors {};
        std::array<RenderModel, 4> groundDiagonalNeighbors {};
        bool groundGeometryEligible = false;
        // Candidate boundary recipe, then resolved before top/body preparation.
        uint8_t groundRimSides = groundAllSides;
        uint8_t groundRimConcaveCorners = 0;
        float groundRimWidth = 0.0f;
        float groundRimDepth = 0.0f;

        // Authored appearance rotation, independent of the neighbor-selected
        // terrain module's orientation. Geometry selection retains this value
        // when it resolves a connected body's final instance transform.
        uint32_t authoredRotationQuarterTurns = 0;

        friend constexpr bool operator==(const Tile&, const Tile&) = default;
    };

    struct IsoFace {
        std::array<Vec3, 4> vertices {};
        Vec3 normal {};
        Vec4 color {};
        RenderSurfaceEffect effect = RenderSurfaceEffect::Standard;
        // Translucent authored faces draw after the opaque scene without
        // writing depth. This keeps decorative volumes from punching holes
        // through water, tiles, and models behind them.
        bool translucent = false;
        bool castsShadows = true;
        bool isResizePreview = false;
        // Where a piece of a SongSheet or SongVeil starts and ends along the border.
        Vec2 songPath {};
    };

    struct WaterSurface {
        GridPosition3 cell {};
        Vec2 position {};
        Vec2 size { 1.0f, 1.0f };
        Vec4 color {};
        float elevation = 0.0f;
        // Tiles from the nearest shore to each corner, up to
        // waterOffshoreLimitTiles: north-west, north-east, south-east,
        // south-west. Open water looks deeper than water along a bank.
        std::array<float, 4> offshore {};
        uint32_t shorelineMask = 0;
        // 0 is still water; 1..4 flow north, east, south and west.
        uint32_t streamDirection = 0;
        // Fade the current where it meets a different flow or still water.
        // Uses WaterShorelineEdge bits, independent of shoreline foam.
        uint32_t streamBoundaryMask = 0;
        // Outward faces bordering open space, in WaterShorelineEdge order.
        // A stacked block reaches the recessed surface of the water below.
        uint32_t exposedSides = 0;
        float sideBaseElevation = static_cast<float>(cell.z);
        bool isEditorPreview = false;
        bool pickable = true;
        bool isResizePreview = false;
    };

    // A transient disturbance evaluated on water surfaces at this elevation.
    // Keeping it in world space makes rings continuous across tile boundaries.
    struct WaterRipple {
        Vec3 position {};
        float ageSeconds = 0.0f;
        float radiusScale = 1.0f;
        float intensity = 1.0f;
    };

    // A rock's ground contact path. Age is measured from the first contact;
    // duration lets the material fade each point in the order it was scraped.
    struct RockScratch {
        Vec3 start {};
        Vec3 end {};
        float ageSeconds = 0.0f;
        float durationSeconds = 0.0f;
        std::uint8_t pattern = 0;
    };

    // A connected fire surface with turbulence advected in path space. The
    // offset keeps its flow continuous across portal segments.
    struct FlameStream {
        float timeSeconds = 0.0f;
        float pathOffset = 0.0f;
        float pathLength = 1.0f;
        float seed = 0.0f;

        bool operator==(const FlameStream&) const = default;
    };

    // A flame occupies a tube in the world. The preparer builds its rounded,
    // animated shell independently of the camera, retaining path-space flow
    // across portal segments.
    struct FlameVolume {
        Vec3 start {};
        Vec3 end {};
        float radius = 0.36f;
        FlameStream flow {};
        Vec4 color { 1.0f, 1.0f, 1.0f, 1.0f };
        float emissiveStrength = 3.2f;
        bool impactEnd = false;
        bool drawOnTop = false;
    };

    // One straight run of a beam of light, drawn as a ribbon turned toward
    // the camera. The shader gives it a hot core, a soft coloured body and
    // streaks that travel away from the emitter; `pathOffset` keeps those
    // running on from one run to the next past a mirror or a portal.
    struct BeamStream {
        float timeSeconds = 0.0f;
        // Distance along the whole beam at which this run starts, and the
        // run's own length, both in tiles.
        float pathOffset = 0.0f;
        float pathLength = 1.0f;
        float seed = 0.0f;
        // Lengths over which the run fades in at its start and out at its
        // end. Zero leaves a clean cut for a join at a mirror or a portal.
        float startFade = 0.0f;
        float endFade = 0.0f;
        // How strongly the run flares where it starts and where it stops:
        // an emitter's mouth, and whatever the beam breaks on.
        float startFlare = 0.0f;
        float endFlare = 0.0f;
        // How much of the run, from its start, lights what stands near it
        // (see appendEffectLights). Nought for a run that is only a picture
        // of light, as the one drawn over terrain is, and for the stretch a
        // beam runs on over the sky.
        float lightLength = 0.0f;
        // The streaks that run down the beam and say which way it goes: how
        // fast, against their usual pace, and how strongly they show.
        float flowSpeed = 1.0f;
        float streakStrength = 1.0f;

        bool operator==(const BeamStream&) const = default;
    };

    // A single curved tongue of fire. Particle::position is its first point;
    // these two points finish a quadratic Bezier curve in world space.
    struct FlameWisp {
        Vec3 control {};
        Vec3 end {};

        bool operator==(const FlameWisp&) const = default;
    };

    struct Particle {
        Vec3 position {};
        Vec2 size { 1.0f, 1.0f };
        float rotationRadians = 0.0f;
        // Optional world-space direction for elongated particles. The scene
        // preparer projects it into the billboard plane; zero uses rotation.
        Vec3 billboardAlignment {};
        // False aligns the quad's U/X axis; true aligns its V/Y axis. Ribbons
        // use V so an authored tail-to-head texture runs along the shot path.
        bool billboardAlignmentUsesY = false;
        bool flipTextureV = false;
        Vec4 color {};
        float emissiveStrength = 1.0f;
        NineSlice textureNineSlice {};
        RenderTexture texture = noTexture;
        // A sprite that would rather be late than wrong. Until its texture
        // has streamed in, a particle draws with the fallback, as a plain
        // white square; one that sets this is left out for those frames.
        bool waitsForTexture = false;
        bool drawOnTop = false;
        int32_t drawOrder = 0;
        std::optional<FlameStream> flameStream;
        // One joined, tapered strip follows this whole curve. Its width is
        // size.x; the flow and soft edges never restart at the strip's joins.
        std::optional<FlameWisp> flameWisp;
        // A run of a beam of light. It needs no texture: billboardAlignment
        // is its direction, size.x its width and size.y its length.
        std::optional<BeamStream> beamStream;
    };

    struct GridOverlay {
        Vec4 color {};
        // Of a plain line, in pixels.
        float width = 0.0f;

        // Painted ground can draw the grid as the joints between flagstones
        // instead: one stone to a cell, with a crevice between neighbours
        // that wanders, chips at the corners and fades in places. Off unless
        // asked for, so a frame that sets only the two fields above gets
        // plain lines everywhere, as the Maker's does. A face that shows no
        // grid shows no seams either, and a face that is not painted ground
        // keeps the lines. Lengths are in tiles.
        struct Seams {
            bool enabled = false;
            // A crevice's average width.
            float width = 0.0f;
            // How far a joint strays to either side of its straight line.
            float wobble = 0.0f;
            // How far into a stone the shade of an edge that looks away from
            // the sun reaches.
            float softness = 0.0f;
            // What the ground's colour is multiplied by in the crevice.
            Vec3 tint { 1.0f, 1.0f, 1.0f };
            // How much paler than the stone the rim of a sunward edge is.
            float wornEdge = 0.0f;
        };
        Seams seams {};
    };

    struct DebugItemLink {
        enum class Style : uint8_t { Dots, Arrows, BidirectionalArrows, Sightline, Stop };
        Vec3 from {};
        Vec3 to {};
        Vec4 color {};
        Style style = Style::Dots;
    };
    static constexpr std::size_t debugItemLinkCapacity = 65536;
    struct DebugItemLabel {
        Vec3 position {};
        GridPosition3 cell {};
        // Three signed 32-bit coordinates, punctuation and the terminator.
        static constexpr std::size_t textCapacity = 40;
        bool operator==(const DebugItemLabel&) const = default;
    };

    struct OutputTransform {
        float exposureEv = defaultExposureEv;
        TonemapCurve curve = TonemapCurve::PbrNeutral;
        bool bloomEnabled = true;
        // The bloom's wide skirt. Off unless asked for, like the island
        // mist: a frame that builds its own output transform gets the core
        // alone, so a fixture that measures where an effect lands is not
        // washed by a glow some sixty pixels wide.
        // PresentationSettings::renderOutputTransform asks for it.
        bool bloomWideEnabled = false;
    };

    // Snapshot of the live water tuning used by the render thread. The
    // authored defaults come from defaultWaterRendering() (WaterConfig.hpp),
    // defined out of line so this widely included header does not depend on
    // the water tuning values.
    struct WaterRendering {
        Vec4 surfaceColor {};
        float depthFade {};
        float primaryRippleOpacity {};
        float secondaryRippleOpacity {};
        float rippleSpatialFrequency {};
        float rippleSpeed {};
        float refractionStrength {};
        float reflectionStrength {};
        float reflectionMaxDistance {};
        float rippleCrestHalfWidth {};
        float rippleHaloWidth {};
        float rippleHaloStrength {};
        float rippleCrestStrength {};
        float secondaryRippleThicknessScale {};
        float underwaterCausticStrength {};
        bool visualizeCausticsOnly = false;
        float primaryShorelineOpacity {};
        float secondaryShorelineOpacity {};
    };

    [[nodiscard]] static WaterRendering defaultWaterRendering();

    RenderFrameData() = default;
    explicit RenderFrameData(FrameArena& arena)
        : tiles(arena, tileCapacity)
        , waterSurfaces(arena, waterSurfaceCapacity)
        , isoFaces(arena, isoFaceCapacity)
        , particles(arena, particleCapacity)
        , flameVolumes(arena, flameVolumeCapacity)
        , overworldFogVolumes(arena, overworldFogVolumeCapacity)
    {
    }

    RenderViewMode viewMode = RenderViewMode::TopDown2D;
    // Procedural, world-space cloud layers below the islands. Asset thumbnails
    // can retain their neutral studio background by disabling this.
    bool skyCloudsEnabled = true;
    // The models background islands are drawn from, as the manifest names
    // them; all cubes, and so no islands, until a frame's builder fills them.
    BackgroundIslandModels backgroundIslandModels {};
    // Where the islands below the board come from.
    enum class BackgroundIslandSource : uint8_t {
        // The level's own, baked when it was saved: backgroundIslands,
        // which holds none for a level that was never baked.
        Baked,
        // A lattice fixed in the world, for a world too wide to bake from
        // one camera: the overworld. See placeBackgroundIslands.
        WorldGrid,
    };
    BackgroundIslandSource backgroundIslandSource = BackgroundIslandSource::Baked;
    std::array<BackgroundIsland, backgroundIslandBakeCapacity> backgroundIslands {};
    uint32_t backgroundIslandCount = 0;
    // Which arrangement the world grid has. Zero takes one from the board's
    // size.
    uint32_t backgroundIslandSeed = 0;
    // Pixels no geometry covers keep backgroundColor exactly: the media
    // that fill the air leave them alone. A Grounded level's frames set it.
    bool flatBackground = false;
    // Linear scene color seen through uncovered pixels.
    Vec3 backgroundColor { 0.03f, 0.04f, 0.06f };
    std::optional<float> cameraPitchDegrees;
    std::optional<float> cameraYawDegrees;
    // An explicit perspective camera pose. Normal gameplay leaves this
    // unset and lets the scene preparer fit the authored board extent. The
    // Debug detached camera sets it so position and aim are independent of
    // the board while every render pass continues to share one camera.
    struct CameraOverride {
        Vec3 position {};
        Vec3 forward { 0.0f, 1.0f, 0.0f };
        float verticalFovDegrees = 60.0f;
        // A forward vector alone doesn't encode the yaw of an overhead view.
        std::optional<Vec3> right {};
    };
    std::optional<CameraOverride> cameraOverride;
    // Pulls the camera back without changing what is framed. The fit rescales
    // to compensate, so this picks a lens rather than a zoom: a larger value is
    // a longer lens with less perspective divergence, and the subject stays the
    // same size on screen.
    //
    // Camera distance is otherwise derived from the size of the fitted area,
    // which is fine for a board but not for a single tile - the thumbnail
    // bake's 3x3 bed put the camera so close that a tile's vertical edges
    // visibly splayed. Unset means the ordinary fitted distance.
    std::optional<float> cameraDistanceMultiplier;
    Lighting lighting {};
    GridOverlay gridOverlay {};
    OutputTransform outputTransform {};
    WaterRendering waterRendering = defaultWaterRendering();
    std::array<WaterRipple, waterRippleCapacity> waterRipples {};
    uint32_t waterRippleCount = 0;
    std::array<RockScratch, rockScratchCapacity> rockScratches {};
    std::size_t rockScratchCount = 0;
    uint32_t boardWidth = 0;
    uint32_t boardHeight = 0;
    uint32_t boardDepth = 1;
    uint32_t gridPickBorder = 0;
    std::optional<CameraExtent> cameraExtent;
    // Optional second fitted extent for a continuous zoom between two views.
    // The overworld uses this to move from one authored screen to the bounds
    // of the whole composed map without integer-quantized camera steps.
    std::optional<CameraExtent> cameraExtentTransitionTarget;
    float cameraExtentTransitionProgress = 0.0f;
    // Translates an explicit fitted extent without quantizing its origin to a
    // cell. Composed overworld transitions use this to pan one screen-sized
    // view smoothly between adjacent screen centers.
    Vec2 cameraOffset {};
    struct ViewportCameraTransform {
        Vec2 clipOffset {};
        float zoom = 1.0f;
    };
    // Applied after fitting so viewport gestures move the visible scene
    // without changing the authored extent or the camera's depth range.
    std::optional<ViewportCameraTransform> viewportCamera;
    WaterGridBounds waterGridBounds;
    Vec2 playerPosition {};
    FrameArray<Tile> tiles;
    FrameArray<WaterSurface> waterSurfaces;
    FrameArray<IsoFace> isoFaces;
    FrameArray<Particle> particles;
    FrameArray<FlameVolume> flameVolumes;
    FrameArray<OverworldFogVolume> overworldFogVolumes;
    // What shows of a piece that something stands in front of. A game's frame
    // draws its outline, the editors' debug view fills it.
    enum class OccludedPieces : uint8_t {
        Hidden,
        Outlined,
        Highlighted,
    };
    OccludedPieces occludedPieces = OccludedPieces::Hidden;
    // Separate draw-only geometry: it never participates in picking, camera
    // fitting, shadows or gameplay. Allocated only when the visualizer is on.
    FrameArray<Tile> debugItemOutlines;
    FrameArray<DebugItemLink> debugItemLinks;
    FrameArray<DebugItemLabel> debugItemLabels;
    GroundSplatTextures groundSplat {};
    struct PaintedGroundMask {
        GroundBlendMask mask;
        // Prepared frames keep their descriptor until their CPU frame lease ends.
        std::shared_ptr<const RenderTexture> texture;
    };
    [[nodiscard]] std::span<PaintedGroundMask> paintedGroundMasks();
    [[nodiscard]] std::span<const PaintedGroundMask> paintedGroundMasks() const;
    // Returns the one-based tile binding, or zero for an unpainted mask.
    [[nodiscard]] uint32_t registerPaintedGroundMask(const GroundBlendMask& mask);
    float requestedGroundRimWidth = 0.0f;
    float requestedGroundRimDepth = 0.0f;
    // Owning optional build output. Exact resolved geometry keys gate reuse;
    // editor drafts and changed profiles can still compile their surfaces live.
    std::shared_ptr<const ProcessedGroundArtifact> processedGroundArtifact;
    bool groundChunksRequested = false;
    bool groundChunkMeshoptimizer = true;
    // The renderer resolves upload readiness before publishing cap lists.
    std::shared_ptr<const GroundChunkGeometry> groundChunks;
    bool groundChunksReady = false;
    RenderTexture groundRockSideTexture = noTexture;
    std::array<GroundSplatRegion, groundSplatRegionCapacity>
        groundSplatRegions {};
    std::size_t groundSplatRegionCount = 0;

    [[nodiscard]] const GroundSplatRegion* groundSplatRegionAt(
        GridPosition3 cell) const
    {
        for (std::size_t index = 0;
             index < groundSplatRegionCount;
             ++index) {
            if (groundSplatRegions[index].contains(cell)) {
                return &groundSplatRegions[index];
            }
        }
        return nullptr;
    }
    float waterAnimationTimeSeconds = 0.0f;
    float effectAnimationTimeSeconds = 0.0f;
    // A monotonic presentation clock for animation transitions. Clip-local
    // times can reset or run backward and therefore cannot measure a fade.
    float animationTransitionTimeSeconds = 0.0f;
    // Fullscreen close/reveal amount for world replacement. Kept in the
    // prepared frame so command recording never reaches back into Application.
    float worldTransitionAmount = 0.0f;

private:
    // These image and descriptor leases must run their destructors, including
    // when a frame is copied out of its arena. Keep one mask per visible
    // region inline. Additional maps in the same region can grow beyond it.
    std::array<PaintedGroundMask, groundSplatRegionCapacity> inlineMasks_;
    std::size_t inlineMaskCount_ = 0;
    std::optional<std::vector<PaintedGroundMask>> extendedMasks_;
};

[[nodiscard]] constexpr std::size_t renderFrameArenaBytes()
{
    // View lists and interpolated mirror beams share the frame's lifetime.
    constexpr std::size_t scratchBytes = std::size_t { 2 } * 1024U * 1024U;
    return scratchBytes +
        arenaBytesFor<RenderFrameData::Tile>(RenderFrameData::tileCapacity) +
        arenaBytesFor<RenderFrameData::WaterSurface>(
            RenderFrameData::waterSurfaceCapacity) +
        arenaBytesFor<RenderFrameData::IsoFace>(
            RenderFrameData::isoFaceCapacity) +
        arenaBytesFor<RenderFrameData::Particle>(
            RenderFrameData::particleCapacity) +
        arenaBytesFor<RenderFrameData::FlameVolume>(
            RenderFrameData::flameVolumeCapacity) +
        arenaBytesFor<RenderFrameData::OverworldFogVolume>(
            RenderFrameData::overworldFogVolumeCapacity) +
        arenaBytesFor<RenderFrameData::Tile>(RenderFrameData::tileCapacity) +
        arenaBytesFor<RenderFrameData::DebugItemLink>(
            RenderFrameData::debugItemLinkCapacity) +
        arenaBytesFor<RenderFrameData::DebugItemLabel>(RenderFrameData::tileCapacity);
}

struct RenderPhaseTiming {
    bool available = false;
    uint32_t samples = 0;
    double latestMilliseconds = 0.0;
    double averageMilliseconds = 0.0;
    double minimumMilliseconds = 0.0;
    double medianMilliseconds = 0.0;
    double p95Milliseconds = 0.0;
    double p99Milliseconds = 0.0;
    double maximumMilliseconds = 0.0;
    double standardDeviationMilliseconds = 0.0;
};

struct RenderMemoryHeapStats {
    bool deviceLocal = false;
    uint64_t blockBytes = 0;
    uint64_t allocationBytes = 0;
    uint64_t usageBytes = 0;
    uint64_t budgetBytes = 0;
};

inline constexpr std::size_t maxRenderMemoryHeaps = 16;

// One of these exists per frame, so its 40 bytes of padding cost nothing. The
// fields stay grouped by subsystem, which is how they are read and reported,
// rather than sorted by size.
struct RenderStats { // NOLINT(clang-analyzer-optin.performance.Padding)
    uint64_t frameIndex = 0;
    uint32_t totalTiles = 0;
    uint32_t scenePreparations = 0;
    uint32_t preparedIsoFaces = 0;
    uint32_t preparedShadowFaces = 0;
    uint32_t pointShadowFaceCandidates = 0;
    uint32_t pointShadowFacesInRange = 0;
    uint32_t pointShadowFacesCulled = 0;
    uint32_t pointShadowModelCandidates = 0;
    uint32_t pointShadowModelsInRange = 0;
    uint32_t pointShadowModelsCulled = 0;
    uint32_t pointShadowCubeFacesRendered = 0;
    uint32_t pointShadowCubeFacesReused = 0;
    uint32_t pointShadowQuadDrawCalls = 0;
    uint32_t pointShadowQuadInstances = 0;
    uint32_t preparedModels = 0;
    uint32_t unavailableModels = 0;
    uint32_t preparedParticles = 0;
    uint32_t particleDrawCalls = 0;
    uint32_t preparedWaterFaces = 0;
    uint32_t preparedEnergyFaces = 0;
    uint32_t preparedEnergyModels = 0;
    uint32_t preparedBlurModels = 0;
    uint32_t persistentRenderables = 0;
    uint32_t reusedRenderableBounds = 0;
    uint32_t rebuiltRenderableBounds = 0;
    uint32_t visibleRenderables = 0;
    uint32_t culledRenderables = 0;
    uint32_t visibleFaces = 0;
    uint32_t drawCalls = 0;
    uint32_t vertices = 0;
    uint32_t triangles = 0;
    // Submitted ground model geometry, excluding the separate painted tops.
    // These counters include repeated scene/reflection submissions like triangles.
    uint64_t groundTrianglesBeforeProcessing = 0;
    uint64_t groundTrianglesAfterProcessing = 0;
    uint64_t groundShadowTrianglesRemoved = 0;
    // Resolved boundary treatment across main and preview; interior tiles stay
    // flat. Requested smoothing can fall back while assets load or capacity is low.
    uint32_t resolvedGroundRimTiles = 0;
    bool groundRimBudgetFallback = false;
    uint32_t reusedGroundRimSurfaces = 0;
    uint32_t generatedGroundRimSurfaces = 0;
    uint64_t groundRimSurfaceCacheHits = 0;
    uint64_t groundRimSurfaceCacheRebuilds = 0;
    uint64_t groundRimSurfaceCacheBytes = 0;
    uint32_t bakedGroundRimSurfaces = 0;
    uint32_t importedGroundRimSurfaces = 0;
    uint64_t groundRimArtifactImports = 0;
    uint32_t groundChunkDraws = 0;
    uint32_t groundChunkTiles = 0;
    uint64_t groundChunkGeometryBytes = 0;
    uint64_t groundChunkOriginalBytes = 0;
    uint64_t groundChunkResidentBytes = 0;
    uint64_t groundChunkStagingBytes = 0;
    uint64_t groundChunkUploads = 0;
    uint64_t groundChunkCacheHits = 0;
    uint64_t groundChunkCacheRebuilds = 0;
    uint64_t groundChunkInputVertices = 0;
    uint64_t groundChunkOutputVertices = 0;
    float groundChunkInputAcmr = 0.0f;
    float groundChunkOutputAcmr = 0.0f;
    bool groundChunksRequested = false;
    bool groundChunkMeshoptimizer = true;
    uint32_t pipelineBinds = 0;
    uint32_t renderPasses = 0;
    uint32_t imageBarriers = 0;
    uint32_t recorderScratchGrowths = 0;
    uint64_t recorderScratchCapacityBytes = 0;
    uint32_t swapchainWidth = 0;
    uint32_t swapchainHeight = 0;
    uint32_t swapchainImages = 0;
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    uint32_t ssaoWidth = 0;
    uint32_t ssaoHeight = 0;
    uint32_t atmosphereWidth = 0;
    uint32_t atmosphereHeight = 0;
    uint32_t atmosphereMediaCount = 0;
    uint64_t atmosphereCompositePixels = 0;
    uint64_t atmosphereUnscissoredPixels = 0;
    uint32_t renderScalePercent = 100;
    uint32_t activeSamples = 1;
    uint32_t sceneDepthBits = 0;
    RenderPhaseTiming assetSchedulingTiming {};
    RenderPhaseTiming frameFenceWaitTiming {};
    RenderPhaseTiming assetMaintenanceTiming {};
    RenderPhaseTiming imageAcquisitionTiming {};
    RenderPhaseTiming commandRecordingTiming {};
    RenderPhaseTiming submitPresentTiming {};
    RenderPhaseTiming recorderSetupTiming {};
    RenderPhaseTiming gameCommandRecordingTiming {};
    RenderPhaseTiming shadowCommandRecordingTiming {};
    RenderPhaseTiming sceneCommandRecordingTiming {};
    RenderPhaseTiming ssaoCommandRecordingTiming {};
    RenderPhaseTiming atmosphereCommandRecordingTiming {};
    RenderPhaseTiming previewCommandRecordingTiming {};
    RenderPhaseTiming outputCommandRecordingTiming {};
    RenderPhaseTiming assetPublicationEventTiming {};
    uint64_t assetPublications = 0;
    uint64_t assetPublicationFrames = 0;
    uint64_t textureUploadSubmissions = 0;
    uint64_t textureUploadCompletions = 0;
    uint32_t textureUploadsInFlight = 0;
    RenderPhaseTiming scenePreparationTiming {};
    RenderPhaseTiming cpuFrameTiming {};
    RenderPhaseTiming gpuFrameTiming {};
    RenderPhaseTiming gpuShadowTiming {};
    RenderPhaseTiming gpuSceneTiming {};
    RenderPhaseTiming gpuSceneRasterTiming {};
    RenderPhaseTiming gpuSceneFacesTiming {};
    RenderPhaseTiming gpuSceneModelsTiming {};
    RenderPhaseTiming gpuSceneDepthPublishTiming {};
    RenderPhaseTiming gpuSceneTranslucencyTiming {};
    RenderPhaseTiming gpuParticleTiming {};
    RenderPhaseTiming gpuSceneMirrorContinuationTiming {};
    RenderPhaseTiming gpuSsaoTiming {};
    RenderPhaseTiming gpuSsaoSnapshotTiming {};
    RenderPhaseTiming gpuSsaoOcclusionTiming {};
    RenderPhaseTiming gpuSsaoCompositeTiming {};
    RenderPhaseTiming gpuAtmosphereTiming {};
    RenderPhaseTiming gpuAtmosphereGlobalTiming {};
    RenderPhaseTiming gpuAtmosphereGlobalIntegrationTiming {};
    RenderPhaseTiming gpuAtmosphereGlobalCompositeTiming {};
    RenderPhaseTiming gpuAtmosphereVolumesTiming {};
    RenderPhaseTiming gpuWeatherTiming {};
    RenderPhaseTiming gpuOutputTiming {};
    uint64_t memorySampleIndex = 0; // Used by the debug UI to detect a fresh sample.
    uint64_t processResidentBytes = 0;
    uint64_t processPeakResidentBytes = 0;
    uint64_t processPrivateBytes = 0;
    // CPU arena payload reservations, included in process memory and excluding
    // allocator overhead. Peak is peak aggregate capacity, not peak bytes used.
    uint64_t frameArenaCount = 0;
    uint64_t frameArenaReservedBytes = 0;
    uint64_t frameArenaPeakReservedBytes = 0;
    uint32_t gpuMemoryBlockCount = 0;
    uint32_t gpuMemoryAllocationCount = 0;
    uint32_t gpuImageAllocationCount = 0;
    uint32_t gpuBufferAllocationCount = 0;
    uint64_t gpuMemoryBlockBytes = 0;
    uint64_t gpuMemoryAllocationBytes = 0;
    uint64_t gpuMemoryPeakAllocationBytes = 0;
    uint64_t gpuMemoryTotalAllocatedBytes = 0;
    uint64_t gpuMemoryTotalFreedBytes = 0;
    uint64_t gpuImageBytes = 0;
    uint64_t gpuBufferBytes = 0;
    // Model vertex/index payload includes uploads and deferred retirements
    // until their fence-safe release. Reserved capacity is requested VkBuffer
    // size, included in GPU allocations and excluding VMA heap overhead.
    uint64_t geometryArenaUsedBytes = 0;
    uint64_t geometryArenaReservedBytes = 0;
    uint32_t geometryArenaBlockCount = 0;
    uint64_t gpuDeviceLocalBytes = 0;
    uint64_t gpuHostVisibleBytes = 0;
    uint64_t gpuLifetimeAllocations = 0;
    uint64_t gpuLifetimeFrees = 0;
    uint32_t gpuMemoryHeapCount = 0;
    std::array<RenderMemoryHeapStats, maxRenderMemoryHeaps>
        gpuMemoryHeaps {};
    float wireframeLineWidth = 1.0f;
    uint64_t pipelineRebuilds = 0;
    uint64_t swapchainRecreations = 0;
    uint64_t swapchainRecreationDeferrals = 0;
    uint64_t renderResourceReconfigurations = 0;
    uint64_t presentQueueRetirementWaits = 0;
    uint32_t retiredRenderResourceSets = 0;
    // Keep byte-sized flags together to avoid padding between counters and
    // phase timings. Stats are populated by name, never serialized by layout.
    bool frustumCullingEnabled = true;
    // FIFO modes deliberately synchronize queue progress with the display.
    // WSI backpressure can surface at an otherwise ordinary frame-slot fence.
    bool fifoPresentationEnabled = false;
    bool parallelScenePreparationEnabled = true;
    bool pointShadowOptimizationsEnabled = true;
    bool recorderScratchReuseEnabled = true;
    bool waterCellCacheEnabled = true;
    uint64_t waterCellCacheRebuilds = 0;
    uint64_t waterCellCacheBytes = 0;
    bool mainSceneHasTranslucency = false;
    bool ssaoColorSnapshotCopied = false;
    bool gpuTimestampsSupported = false;
    bool processMemoryAvailable = false;
    bool wireframeEnabled = false;
    bool rendererReconfigurationPending = false;
};

} // namespace sokoban
