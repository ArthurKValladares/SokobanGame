#pragma once

#include "engine/Geometry.hpp"
#include "engine/Math.hpp"
#include "engine/render/GroundRimSurfaceCache.hpp"
#include "engine/render/RenderTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace sokoban {

class TaskSystem;
struct GroundChunkGeometry;

struct TileRenderLayout {
    Vec2 boardBottomLeft {};
    Vec2 tileSize {};
};

struct IsoRenderLayout {
    Vec3 cameraPosition {};
    Vec3 cameraRight {};
    Vec3 cameraUp {};
    Vec3 cameraForward {};
    Vec2 projectedCenter {};
    float focalLength = 1.0f;
    float fitScale = 1.0f;
    float nearestDepth = 0.0f;
    float farthestDepth = 1.0f;
};

// Where a projected point is on a target of that many pixels.
[[nodiscard]] constexpr Vec2 clipToPixels(Vec3 clip, Vec2 extent)
{
    return {
        (clip.x + 1.0f) * 0.5f * extent.x,
        (1.0f - clip.y) * 0.5f * extent.y,
    };
}

// The same transform as projectIsoPointToClip, as a matrix.
//
// The two exist together on purpose. The matrix is what the GPU gets, so that
// vertices can arrive in world space and every shader can ask where it is.
// The scalar form stays because the CPU still projects for picking and for
// camera fitting, and because it clamps view-space z to a small positive
// value where the matrix cannot - a matrix has no way to express "and if this
// point is behind the camera, pretend it is just in front". Nothing rendered
// is ever behind the camera, so the clamp does not change any drawn pixel;
// picking rays are the case that relies on it.
//
// IsoScenePreparerTests pins the two against each other across a grid of
// points and camera states. Change one and the test tells you about the
// other.
[[nodiscard]] Mat4 isoClipFromWorld(
    const IsoRenderLayout& layout,
    Vec2 renderExtent);
// Projection without the rigid view transform. SSAO uses it and its inverse
// to round-trip copied depth through view space in physical scene units.
[[nodiscard]] Mat4 isoClipFromView(
    const IsoRenderLayout& layout,
    Vec2 renderExtent);


struct ShadowRenderLayout {
    Vec3 lightRight {};
    Vec3 lightUp {};
    Vec3 lightForward {};
    Vec3 center {};
    float halfWidth = 1.0f;
    float halfHeight = 1.0f;
    float nearestDepth = 0.0f;
    float farthestDepth = 1.0f;
};

// The rectangle of the board the camera frames, in world units: the frame's
// camera extent, panned by its offset and part-way to its transition target,
// or the whole board when the frame fits the camera to its content.
// boardCameraPose aims the camera at the same rectangle, so something
// placed around it follows an overworld pan and a zoom out to the whole map.
struct FramedBoardArea {
    Vec2 minimum {};
    Vec2 maximum {};
};
[[nodiscard]] FramedBoardArea framedBoardArea(const RenderFrameData& frameData);

// The camera a frame is drawn through into a target of `renderExtent`
// pixels, as the renderer works it out, for whoever has to agree with it
// about where a pixel looks.
[[nodiscard]] IsoRenderLayout isoRenderLayout(
    const RenderFrameData& frameData, Vec2 renderExtent);

// The eight corners of the box a tile's geometry stands in, in world units:
// what the camera fit and the depth range take a tile to be. A ground tile
// with a rocky underside reaches down and outward by that much.
[[nodiscard]] std::array<Vec3, 8> isoTileCorners(const RenderFrameData::Tile& tile);

// The rectangle of a level plane a view sees, in world units: what its four
// corners' rays meet of the plane at `planeHeight`, with a little to spare.
// Nothing when a corner's ray never comes down to the plane.
[[nodiscard]] std::optional<FramedBoardArea> visiblePlaneArea(
    const IsoRenderLayout& layout, Vec2 renderExtent, float planeHeight);

// Where the camera stands for a frame. It follows from the frame alone and
// not from the size of what the frame is drawn into, so whatever has to
// agree with the renderer about the view can ask before a scene is
// prepared.
[[nodiscard]] Vec3 isoCameraPosition(const RenderFrameData& frameData);

// The sun's orthographic shadow transform, as a matrix. Same relationship to
// projectShadowPoint that isoClipFromWorld has to projectIsoPointToClip, with
// one caveat that matters: projectShadowPoint *clamps* the depth it returns to
// [0, 1], and a matrix cannot. Whoever uses this has to clamp z themselves, or
// geometry outside the sun's depth range samples past the edge of the shadow
// map rather than at it. The shaders do it on the line after the multiply.
[[nodiscard]] Mat4 shadowClipFromWorld(const ShadowRenderLayout& layout);

struct ModelTransformPoints {
    Vec3 origin {};
    Vec3 xPoint {};
    Vec3 yPoint {};
    Vec3 zPoint {};

    [[nodiscard]] Vec3 place(Vec3 modelPoint) const
    {
        return origin + (xPoint - origin) * modelPoint.x +
            (yPoint - origin) * modelPoint.y + (zPoint - origin) * modelPoint.z;
    }
};

enum class PreparedSurfaceMaterial : uint8_t {
    Standard,
    Water,
    MirrorEnergy,
    GateEnergy,
    EnemyGateEnergy,
    LinkedObjectAura,
    // Splat-mapped ground: only the upward-facing top of a ground tile uses
    // it; the sides are authored glTF rock bodies with sandstone materials.
    GroundSplat,
    // One displaced face of a baked ground or cliff body, rock and paint.
    GroundBody,
    PortalEnergy,
    PortalBeam,
    SongCarpet,
    SongSheet,
    SongVeil,
    ResizePreview,
};

// The materials drawn by the animated energy shaders: mirror projections,
// gates, linked-object auras, portals and a bard's song. They are blended, cast no shadow
// and are never picked. Every place that sorts a surface into one of those
// groups asks here, so a new energy material is added in one place.
[[nodiscard]] constexpr bool isEnergyMaterial(
    PreparedSurfaceMaterial material) noexcept
{
    switch (material) {
    case PreparedSurfaceMaterial::MirrorEnergy:
    case PreparedSurfaceMaterial::GateEnergy:
    case PreparedSurfaceMaterial::EnemyGateEnergy:
    case PreparedSurfaceMaterial::LinkedObjectAura:
    case PreparedSurfaceMaterial::PortalEnergy:
    case PreparedSurfaceMaterial::PortalBeam:
    case PreparedSurfaceMaterial::SongCarpet:
    case PreparedSurfaceMaterial::SongSheet:
    case PreparedSurfaceMaterial::SongVeil:
        return true;
    case PreparedSurfaceMaterial::Standard:
    case PreparedSurfaceMaterial::Water:
    case PreparedSurfaceMaterial::GroundSplat:
    case PreparedSurfaceMaterial::GroundBody:
    case PreparedSurfaceMaterial::ResizePreview:
        return false;
    }
    return false;
}

// The energy material a frame effect is drawn with, and Standard for every
// other effect. Ground splat and plate energy are decided elsewhere, from
// more than the effect alone.
[[nodiscard]] constexpr PreparedSurfaceMaterial energyMaterialOrStandard(
    RenderSurfaceEffect effect) noexcept
{
    switch (effect) {
    case RenderSurfaceEffect::MirrorEnergy:
        return PreparedSurfaceMaterial::MirrorEnergy;
    case RenderSurfaceEffect::GateEnergy:
        return PreparedSurfaceMaterial::GateEnergy;
    case RenderSurfaceEffect::EnemyGateEnergy:
        return PreparedSurfaceMaterial::EnemyGateEnergy;
    case RenderSurfaceEffect::LinkedObjectAura:
        return PreparedSurfaceMaterial::LinkedObjectAura;
    case RenderSurfaceEffect::PortalEnergy:
        return PreparedSurfaceMaterial::PortalEnergy;
    case RenderSurfaceEffect::PortalBeam:
        return PreparedSurfaceMaterial::PortalBeam;
    case RenderSurfaceEffect::SongCarpet:
        return PreparedSurfaceMaterial::SongCarpet;
    case RenderSurfaceEffect::SongSheet:
        return PreparedSurfaceMaterial::SongSheet;
    case RenderSurfaceEffect::SongVeil:
        return PreparedSurfaceMaterial::SongVeil;
    case RenderSurfaceEffect::Standard:
    case RenderSurfaceEffect::GroundSplat:
    case RenderSurfaceEffect::PlateEnergy:
        return PreparedSurfaceMaterial::Standard;
    }
    return PreparedSurfaceMaterial::Standard;
}

[[nodiscard]] constexpr bool isEnergyEffect(RenderSurfaceEffect effect) noexcept
{
    return isEnergyMaterial(energyMaterialOrStandard(effect));
}

static_assert(isEnergyEffect(RenderSurfaceEffect::MirrorEnergy));
static_assert(isEnergyEffect(RenderSurfaceEffect::GateEnergy));
static_assert(isEnergyEffect(RenderSurfaceEffect::EnemyGateEnergy));
static_assert(isEnergyEffect(RenderSurfaceEffect::LinkedObjectAura));
static_assert(isEnergyEffect(RenderSurfaceEffect::PortalEnergy));
static_assert(isEnergyEffect(RenderSurfaceEffect::PortalBeam));
static_assert(isEnergyEffect(RenderSurfaceEffect::SongCarpet));
static_assert(isEnergyEffect(RenderSurfaceEffect::SongSheet));
static_assert(isEnergyEffect(RenderSurfaceEffect::SongVeil));
static_assert(!isEnergyEffect(RenderSurfaceEffect::Standard));
static_assert(!isEnergyEffect(RenderSurfaceEffect::GroundSplat));
static_assert(!isEnergyEffect(RenderSurfaceEffect::PlateEnergy));

struct PreparedIsoFace {
    // What the GPU draws. World space since C1; the vertex shader applies the
    // camera.
    std::array<Vec3, 4> worldVertices {};
    Vec3 normal {};
    Vec4 color {};
    GridPosition3 cell {};
    GridPosition pickBoundsCell {};
    bool blurBehind = false;
    bool showGrid = false;
    bool isEditorPreview = false;
    bool pickable = false;
    bool pickOutsideBoard = false;
    bool portalAperture = false;
    // Cap subpatches keep world-grid coordinates even in assignment-color mode.
    bool groundRimSurface = false;
    // Only actual ground caps receive rock scratches; cliff tops share the
    // same material shader but retain their own eligibility.
    bool rockScratchGround = false;
    std::array<float, 4> groundRimWallCoverage {};
    // A piece of a song's border has its IsoFace::songPath here.
    Vec2 gridSize {};
    PreparedSurfaceMaterial material = PreparedSurfaceMaterial::Standard;
    std::array<float, 4> waterOffshore {};
    uint32_t shorelineMask = 0;
    uint32_t streamDirection = 0;
    uint32_t streamBoundaryMask = 0;
    float depth = 0.0f;
    std::optional<GroundSplatTextures> groundSplat;
    GridPosition groundSplatOrigin {};
    // packGroundBodyFlags and the cell's base, for GroundBody faces alone.
    uint32_t groundBodyFlags = 0;
    float groundBodyBase = 0.0f;

    // Where the coordinates across a level face start.
    [[nodiscard]] constexpr Vec2 worldOrigin() const { return xy(worldVertices[0]); }
};

struct PreparedParticle {
    // World space, like every other scene quad since C1. The billboard is
    // built from the camera basis, but the corners it produces are ordinary
    // world points and the vertex shader projects them.
    std::array<Vec3, 4> vertices {};
    Vec4 color {};
    float emissiveStrength = 1.0f;
    NineSlice textureNineSlice {};
    RenderTexture texture = noTexture;
    float depth = 0.0f;
    bool flipTextureV = false;
    bool waitsForTexture = false;
    bool drawOnTop = false;
    int32_t drawOrder = 0;
    std::optional<RenderFrameData::FlameStream> flameStream;
    // x selects a tube (1) or curved wisp (2). yz remap U around a tube or
    // V along the complete wisp; w scales density.
    Vec4 flameSurface {};
    Vec3 flameAxis {};
    // Axial normal component at the two rings bounding a rounded cap patch.
    Vec2 flameCapT {};
    // Distance remaining at each ring, and the length of the impact dissolve.
    // A zero length leaves portal joins and freely advancing tips untouched.
    Vec3 flameImpact {};
    // A run of a beam of light, and the ribbon's width in tiles so that the
    // shader's detail keeps its proportions whatever the run's length.
    std::optional<RenderFrameData::BeamStream> beamStream;
    float beamWidth = 0.0f;
};

// Persistent, Vulkan-free identity and world bounds for one source
// renderable. PreparedRenderScene owns a frame-local snapshot of these values;
// the preparer's cache may therefore advance while an older prepared frame is
// still leased by the renderer.
struct PreparedRenderable {
    enum class Kind : uint8_t {
        Tile,
        WaterSurface,
        IsoFace,
    };
    static constexpr std::size_t kindCount = 3;

    Kind kind = Kind::Tile;
    std::size_t sourceIndex = 0;
    uint64_t identity = 0;
    uint64_t boundsRevision = 0;
    Aabb worldBounds;
    bool boundsReused = false;
    // Main color/depth visibility only. Picking and shadow lists deliberately
    // do not consume this classification yet.
    bool mainSceneVisible = true;
};

struct PreparedPointShadowCasters {
    // Indices retain source order so culling cannot perturb depth-tie behavior.
    std::vector<std::size_t> faceIndices;
    std::vector<std::size_t> modelTileIndices;
};

struct PreparedGroundChunkDraw {
    std::size_t chunkIndex = 0;
    std::array<std::size_t, 64> tileIndices {};
    uint32_t tileCount = 0;
    bool mainSceneVisible = false;
    // Picking eligibility is a scene-owned snapshot indexed by stable tileSlot.
    uint64_t pickableTiles = 0;
};

// CPU scene work shared by every pass in one submitted frame.
// Index lists point into the source RenderFrameData or the face pool and keep
// pass recording free of geometry regeneration, culling, and sorting.
struct PreparedRenderScene {
    Vec2 renderExtent { 1.0f, 1.0f };
    TileRenderLayout tileLayout;
    IsoRenderLayout isoLayout;
    ShadowRenderLayout shadowLayout;
    bool hasTranslucentContent = false;
    std::vector<PreparedIsoFace> isoFaces;
    std::vector<std::size_t> opaqueFaceIndices;
    std::vector<std::size_t> translucentFaceIndices;
    // Where the blended tail of opaqueFaceIndices begins. Faces before it
    // are fully opaque and sorted nearest first; faces from it on carry a
    // sub-1.0 alpha, need the blend unit, and are sorted farthest first.
    // Equal to the list's size when the whole list is in painter's order.
    std::size_t opaqueBlendedFirst = 0;
    std::vector<std::size_t> pickFaceIndices;
    std::vector<std::size_t> opaqueModelIndices;
    std::vector<std::size_t> translucentModelIndices;
    std::vector<PreparedParticle> particles;
    std::vector<std::array<Vec3, 4>> shadowFaces;
    std::vector<Aabb> shadowFaceBounds;
    std::vector<std::size_t> shadowModelIndices;
    // Immutable owning geometry remains valid when a newer frame rebuilds it.
    std::shared_ptr<const GroundChunkGeometry> groundChunks;
    std::vector<PreparedGroundChunkDraw> groundChunkDraws;
    std::vector<uint8_t> groundChunkTileMask;
    std::array<PreparedPointShadowCasters,
        RenderFrameData::pointLightCapacity> pointShadowCasters;
    uint32_t pointShadowFaceCandidates = 0;
    uint32_t pointShadowFacesInRange = 0;
    uint32_t pointShadowFacesCulled = 0;
    std::vector<PreparedRenderable> renderables;
    bool frustumCullingEnabled = true;
    uint32_t reusedRenderableBounds = 0;
    uint32_t rebuiltRenderableBounds = 0;
    uint32_t visibleRenderables = 0;
    uint32_t culledRenderables = 0;
    // Snapshots belong to this prepared scene, just like its owning face lists.
    uint32_t reusedGroundRimSurfaces = 0;
    uint32_t generatedGroundRimSurfaces = 0;
    uint64_t groundRimSurfaceCacheHits = 0;
    uint64_t groundRimSurfaceCacheRebuilds = 0;
    uint64_t groundRimSurfaceCacheBytes = 0;
    uint32_t bakedGroundRimSurfaces = 0;
    uint32_t importedGroundRimSurfaces = 0;
    uint64_t groundRimArtifactImports = 0;
};

// Owns all Vulkan-free projection, culling, sorting, and picking behavior.
// prepare() reuses the capacities in its output, allowing the renderer to
// retain one scratch scene per CPU frame slot without function-static state.
class IsoScenePreparer {
public:
    void prepare(
        const RenderFrameData& frameData,
        Vec2 renderExtent,
        PreparedRenderScene& output,
        TaskSystem* auxiliaryTasks = nullptr) const;

    // Developer toggle for the opaque face order.
    //
    // Front-to-back is the default: it lets the depth test reject occluded
    // fragments before the fragment shader runs. Back-to-front is the
    // painter's order this renderer used previously, and it hides a whole
    // class of defect, because with VK_COMPARE_OP_LESS_OR_EQUAL two
    // coincident opaque surfaces are resolved by whichever draws last. Tiles
    // emit all four sides, and faces
    // appended through RenderFrameData::isoFaces are not CPU back-face culled
    // at all, so exact ties do occur - most often where faces are near
    // edge-on, which is the far row at the top of the screen.
    //
    // Exposed so an ordering artefact can be ruled in or out in one click
    // rather than by editing code and rebuilding.
    [[nodiscard]] bool opaqueFrontToBackSort() const
    {
        return opaqueFrontToBackSort_;
    }
    void setOpaqueFrontToBackSort(bool enabled)
    {
        opaqueFrontToBackSort_ = enabled;
    }

    [[nodiscard]] bool frustumCulling() const
    {
        return frustumCulling_;
    }
    void setFrustumCulling(bool enabled)
    {
        frustumCulling_ = enabled;
    }

    void setPointShadowRangeCulling(bool enabled)
    {
        pointShadowRangeCulling_ = enabled;
    }

    [[nodiscard]] static std::optional<GridPosition3> pickGridCell(
        const PreparedRenderScene& scene,
        Vec2 pixelPosition,
        Vec2 outputExtent,
        uint32_t boardWidth,
        uint32_t boardHeight,
        uint32_t gridPickBorder = 0);
    [[nodiscard]] static std::optional<GridPosition3> pickPortalCell(
        const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent,
        uint32_t boardWidth, uint32_t boardHeight, uint32_t gridPickBorder);

    // Picks empty space as well as rendered tiles. The plane is at the top of
    // the chosen layer, where editor pick faces and previews meet.
    [[nodiscard]] static std::optional<GridPosition3> pickGridCellOnPlane(
        const PreparedRenderScene& scene, Vec2 pixelPosition,
        Vec2 outputExtent, int layer);

    // Continuous world-tile position under the pointer on a splattable ground
    // top, for brush painting. Unlike pickGridCell this resolves *within* a
    // tile - a brush has to land where the pointer is, not at a cell centre -
    // and is perspective-correct, so a stroke does not drift toward the far
    // edge of a tile under the isometric projection.
    //
    // Returns nothing when the pointer is not over paintable ground.
    //
    // The result carries the surface's world Z as well as its tile position.
    // Painting only needs x/y, but an overlay drawn at an assumed height sits
    // visibly off the surface under an isometric projection, and the error
    // grows with distance from the camera.
    [[nodiscard]] static std::optional<Vec3> pickGroundPoint(
        const PreparedRenderScene& scene,
        Vec2 pixelPosition,
        Vec2 outputExtent);

    // A face as picking sees it: its corners in normalised device
    // coordinates, with the view-space w that produced them.
    struct ProjectedFace {
        std::array<Vec3, 4> corners {};
        std::array<float, 4> clipW {};
    };
    [[nodiscard]] static ProjectedFace projectFace(
        const PreparedRenderScene& scene, const std::array<Vec3, 4>& vertices);
    [[nodiscard]] static Vec3 projectIsoPoint(
        const IsoRenderLayout& layout,
        Vec2 renderExtent,
        Vec3 point);
    [[nodiscard]] static ModelTransformPoints modelTransformPoints(
        const RenderFrameData::Tile& tile);
    // worldFromModel for a model-backed tile: the three axis columns of the
    // authored transform, then its origin. Composing this with the camera's
    // clipFromWorld gives exactly what modelClipTransform returns, which is
    // what IsoScenePreparerTests checks.
    [[nodiscard]] static std::array<Vec4, 4> modelWorldTransform(
        const RenderFrameData::Tile& tile);
    // The same thing with the camera already baked in. The renderer stopped
    // using this at C1 and it survives as the reference the world-space form
    // is tested against, plus the CPU-side answer for anything that wants a
    // model's screen position without a round trip through the GPU.
    [[nodiscard]] static std::array<Vec4, 4> modelClipTransform(
        const IsoRenderLayout& layout,
        Vec2 renderExtent,
        const RenderFrameData::Tile& tile);
    [[nodiscard]] static Vec4 projectShadowPoint(
        const ShadowRenderLayout& layout,
        Vec3 point);

private:
    // What makes the renderable at one index the same one as last frame.
    struct RenderableSource {
        GridPosition3 cell {};
        RenderModel model = cubeModel;
        uint64_t id = 0;
        uint32_t tag = 0;
        friend bool operator==(const RenderableSource&, const RenderableSource&) = default;
    };

    struct CachedRenderable {
        std::array<Vec3, 8> points {};
        std::size_t pointCount = 0;
        RenderableSource source;
        uint64_t identity = 0;
        uint64_t boundsRevision = 0;
        Aabb worldBounds;
    };

    // Records a renderable and returns whether the main scene can see it.
    // Nothing is culled without a frustum.
    bool addRenderable(PreparedRenderScene& scene, const Frustum* culledTo,
        PreparedRenderable::Kind kind, std::size_t sourceIndex,
        const RenderableSource& source, std::span<const Vec3> points) const;
    // The one part of the face lists that records renderables, and so the one
    // that has to be a member.
    void appendWaterFaces(PreparedRenderScene& scene,
        const RenderFrameData& frameData, const Frustum* culledTo) const;

    // By PreparedRenderable::Kind.
    mutable std::array<std::vector<CachedRenderable>, PreparedRenderable::kindCount> renderableCaches_;
    // isoTileCorners of every tile of the frame being prepared.
    mutable std::vector<std::array<Vec3, 8>> tileCorners_;
    // Updated before auxiliary tasks start; visible and shadow preparation
    // read the same owning geometry, then copy it into frame-local outputs.
    mutable GroundRimSurfaceCache groundRimSurfaceCache_;
    mutable std::vector<std::size_t> groundChunkTileOrder_;
    mutable uint64_t nextRenderableIdentity_ = 1;
    bool opaqueFrontToBackSort_ = true;
    bool frustumCulling_ = true;
    bool pointShadowRangeCulling_ = true;
};

} // namespace sokoban
