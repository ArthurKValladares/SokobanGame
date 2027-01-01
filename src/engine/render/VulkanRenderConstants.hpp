#pragma once

#include "engine/Math.hpp"
#include "engine/render/IslandShadow.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/WeatherLook.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

namespace sokoban {

// Scene descriptor set bindings that hold a single image each: the shadow map,
// the sampled scene color copy, the post-processing inputs, the scene target
// itself, which the tonemap pass reads, and the cloud light map. The model
// texture array is the remaining binding. Kept here so the descriptor pool
// sizing and the device sampled-image limit check agree on the count.
inline constexpr uint32_t sceneSingleImageBindings = 18;

// Four explicit 32-bit integer lanes with the size and alignment of a GLSL
// uvec4 under std140 and std430. Keeping this separate from Math.hpp avoids
// making an integer GPU transport type look like general-purpose engine
// math.
struct alignas(16) GpuMaterialUint4 {
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t z = 0;
    uint32_t w = 0;
};

static_assert(sizeof(GpuMaterialUint4) == 16);
static_assert(alignof(GpuMaterialUint4) == 16);

struct PointLightUniform {
    Vec4 positionAndRange {};
    // rgb is the already-scaled linear radiance. w is 1 / range^2, which
    // turns the per-fragment range normalization into a multiply. The
    // unmodified range remains in positionAndRange.w for cube-shadow depth.
    Vec4 radianceAndInverseRangeSquared {};
    Vec4 shadowOptions {};
};

struct RockScratchUniform {
    Vec4 startAndAge {};
    Vec4 endPatternAndDuration {};
};

inline constexpr std::size_t waterContactCapacity = 32;

struct WaterContactUniform {
    Vec4 centerAndElevation {};
    // xy=waterline half extents, z=corner radius, w=rotation in radians.
    Vec4 halfExtentAndRadius {};
};

// Everything the GPU needs to know about the frame that is not per draw: the
// camera it renders through, the sun's shadow transform, and the point lights.
// One uniform buffer, written once per frame per descriptor set.
//
// The camera lives here because before C1 there was no camera on the GPU at
// all. The CPU projected every vertex and pushed clip-space corners, so the
// only spatial frame a shader could reach was the sun's shadow frustum, which
// it inverted to guess at a world position. Vertices now arrive in world
// space and every stage can simply ask where it is.
struct SceneFrameUniform {
    Mat4 clipFromWorld {};
    // Orthographic, and the w it produces is always 1. The z must still be
    // clamped to [0, 1] by whoever uses it: projectShadowPoint clamped on the
    // CPU, and a matrix has no way to. Without the clamp, geometry outside
    // the sun's depth range samples past the edge of the shadow map instead
    // of at it.
    Mat4 shadowFromWorld {};
    // xyz is the camera in world space. Specular and any view-dependent term
    // derives its view direction from this and the fragment's world position,
    // rather than from the isometric constant that used to be compiled in.
    Vec4 cameraPositionAndNearPlane {};
    std::array<PointLightUniform, RenderFrameData::pointLightCapacity>
        pointLights {};
    Vec4 pointLightMeta {};
    // xyz is the impact's world-space surface position; w is age in seconds.
    std::array<Vec4, RenderFrameData::waterRippleCapacity> waterRipples {};
    // x is the active count; y is the ripple lifetime in seconds.
    Vec4 waterRippleMeta {};
    // x is diffuse softness; y is normal detail; z is the roughness floor.
    Vec4 stylizedSurface {};
    std::array<RockScratchUniform, RenderFrameData::rockScratchCapacity>
        rockScratches {};
    // x=count, y=lifetime, z=hold before fading, w=maximum material opacity.
    Vec4 rockScratchMeta {};
    // x=radius scale, y=intensity. Small skips use one delicate ring.
    std::array<Vec4, RenderFrameData::waterRippleCapacity> waterRippleStyles {};
    // Transparent Ice does not write the opaque depth sampled by water.
    std::array<WaterContactUniform, waterContactCapacity> waterContacts {};
    Vec4 waterContactMeta {}; // x=active contact count
    // The cloud light, exactly as cloudLightLanes in SceneDrawLanes.hpp
    // returns it. All zero when it is off.
    Vec4 cloudLightProjection {};
    Vec4 cloudLightMapArea {};
    Vec4 cloudLightStrength {};
    // The wind that sways grass and foliage; windLanes in SceneDrawLanes.hpp.
    Vec4 windDirectionAndTime {};
    Vec4 windSway {};
    // The grid as the joints between flagstones; groundSeamLanes in
    // SceneDrawLanes.hpp. All zero when the grid is plain lines.
    Vec4 groundSeamShape {};
    Vec4 groundSeamTint {};
    // The island's shadow on the clouds, exactly as islandShadowLanes in
    // IslandShadow.hpp returns it. All zero when there is none.
    Vec4 islandShadowArea {};
    Vec4 islandShadowPlane {};
    std::array<GpuMaterialUint4, islandShadowGridLanes> islandShadowGrid {};
    // What the weather_*.glsl shaders read. All zero when there is none.
    WeatherUniform weather {};
};

static_assert(sizeof(PointLightUniform) == 48);
static_assert(sizeof(RockScratchUniform) == 32);
static_assert(offsetof(RockScratchUniform, startAndAge) == 0);
static_assert(offsetof(RockScratchUniform, endPatternAndDuration) == 16);
static_assert(sizeof(WaterContactUniform) == 32);
static_assert(offsetof(WaterContactUniform, centerAndElevation) == 0);
static_assert(offsetof(WaterContactUniform, halfExtentAndRadius) == 16);
static_assert(offsetof(SceneFrameUniform, waterContacts) == 9296);
static_assert(offsetof(SceneFrameUniform, waterContactMeta) == 10320);
static_assert(offsetof(SceneFrameUniform, cloudLightProjection) == 10336);
static_assert(offsetof(SceneFrameUniform, cloudLightStrength) == 10368);
static_assert(offsetof(SceneFrameUniform, windSway) == 10400);
static_assert(offsetof(SceneFrameUniform, groundSeamTint) == 10432);
static_assert(offsetof(SceneFrameUniform, islandShadowArea) == 10448);
static_assert(offsetof(SceneFrameUniform, islandShadowGrid) == 10480);
static_assert(offsetof(SceneFrameUniform, weather) == 12016);
// Every device takes a uniform range of 16 KB.
static_assert(sizeof(SceneFrameUniform) <= 16384);
// The grid travels as words and arrives as lanes of four.
static_assert(sizeof(IslandShadowLanes::grid) ==
    sizeof(SceneFrameUniform::islandShadowGrid));

// The camera and sun transforms a frame renders through, in the form the
// uniform buffer wants them. Built by the recorder from the prepared scene's
// layouts so that VulkanSceneDescriptors never has to know what an isometric
// layout is.
struct SceneCamera {
    Mat4 clipFromWorld {};
    Mat4 shadowFromWorld {};
    Vec3 position {};
    float nearPlane = 0.0f;
    // The rectangle the cloud light map was drawn over for this view. A
    // view the map was not drawn for has none, and no cloud light.
    std::optional<CloudLightMapArea> cloudLightMap;
    // The island's shadow on the clouds, for what this view sees.
    IslandShadowLanes islandShadow {};
    // Borrowed for the call. Null for a view with no weather.
    const WeatherUniform* weather = nullptr;
};

// What the w of a corner in GpuDrawInstance::vertices means.
//
// Most quads are scene geometry in world space and the vertex shader applies
// the camera to them. The UI, the top-down 2D board and the grid overlay are
// authored directly in clip space - they have no world position and must not
// be projected - so they say so here. Getting this wrong is not subtle: a
// clip-space quad run through the camera lands somewhere off screen, and the
// first symptom is a window with nothing in it.
inline constexpr float worldSpaceQuad = 1.0f;
inline constexpr float clipSpaceQuad = 0.0f;

// Everything one draw needs that is not shared by the frame.
//
// T1 moved this out of push constants and into a storage buffer: a scene draw
// writes one entry and reads it back by instance index, which is what lets
// consecutive draws sharing a pipeline collapse into a single instanced draw.
// It was one vkCmdPushConstants(256) + vkCmdDraw(6) per quad before, and a
// board of any size is on the order of a thousand quads.
//
// Shadow draws use the same block through both transports. Batched sun and
// point-light quads live in the instance buffer; mesh transforms and the
// capacity-independent point-quad fallback still arrive as push constants.
// Nothing in a shadow pass reads material state, so one layout can serve both.
// Which shading path a draw takes. Lives in GpuDrawInstance::textureOptions.x
// and is what the scene, mirror and UI fragment shaders branch on.
//
// One numeric space, previously written down in four places: ModelMaterialMode
// covered 0 to 2, a lone constant named 5, a nested ternary in the recorder
// produced 3, 4, 6 and 7 as bare floats, and each shader repeated whichever
// values it happened to care about.
//
// shaders/include/DrawMode.glsl mirrors these values and DrawModeTests pins the
// two together, so the numbering can no longer drift.
enum class DrawMaterialMode : uint8_t {
    Untextured = 0,
    ManifestTexture = 1,
    GltfMaterial = 2,
    FontGlyph = 3,
    PanelArtwork = 4,
    ProceduralTexture = 5,
    SceneImage = 6,
    TextureImage = 7,
    FlameStream = 8,
    ResizePreview = 9,
    UiColorGradient = 10,
    BeamStream = 11,
    UiLatticeSurface = 12,
};

// The lane is a float because every other lane of that vec4 is one; the shader
// recovers the integer with int(x + 0.5).
[[nodiscard]] constexpr float shaderValue(DrawMaterialMode mode)
{
    return static_cast<float>(static_cast<uint32_t>(mode));
}

// What portal_energy.frag.glsl draws; passData[0].x.
enum class PortalDrawMode : uint32_t {
    Opening = 0,
    Beam = 1,
    // No color, only the depth of an opening that is seen from the front.
    OpeningDepth = 2,
    // The line round an opening that something stands in front of.
    OccludedOpening = 3,
    // No color either, and the opening from both sides.
    OpeningShape = 4,
};

[[nodiscard]] constexpr float shaderValue(PortalDrawMode mode)
{
    return static_cast<float>(static_cast<uint32_t>(mode));
}

// What a model draw puts in GpuDrawInstance::gridColor.w to say it is a model.
//
// Only the sign is the contract; the shaders test `< 0.0` and isModelDraw() in
// shaders/include/DrawMode.glsl is the one place that spelling lives. The value
// is -1 because it has to be a colour alpha the rest of the time.
//
// This is a flag hidden in an alpha channel, which is not a design anyone would
// choose. It survives because gridColor has no free lane and it is doing two
// jobs at once: it tells the fragment stage which of the two claimants of
// materialOptions.y and .z is speaking, and, because gridMask() bails on a
// non-positive grid alpha, it is also what keeps a model from picking up a grid
// overlay. See the lane table on GpuDrawInstance below.
inline constexpr float modelDrawMarkerAlpha = -1.0f;

// A fixed 256-byte block, so the lanes below are a union rather than a record:
// which draw kind wrote an instance decides what its lanes mean. Two rules keep
// that readable, and both are load-bearing.
//
// First, a pipeline only ever sees its own draws. ground_splat.frag reads
// textureOptions.x as a base texture handle and water.frag reads it as a ripple
// frequency, while the scene, mirror and UI shaders read it as a DrawMaterialMode
// - and none of them can be handed another's instance, so those three meanings
// never meet. Most of the apparent overloading is this, and it is safe.
//
// Second, inside the scene pipeline, where quad draws and model draws really do
// share one fragment shader, modelDrawMarkerAlpha separates them.
//
//   lane                 quad draw                      model draw
//   -------------------  -----------------------------  --------------------------
//   materialOptions.x    blur-behind flag, or the        blur-behind flag
//                        face world origin X on ground
//   materialOptions.y    grid cell width                 scrolling-material UV offset
//   materialOptions.z    grid cell height                manifest texture index
//   materialOptions.w    +/- ice blur radius,            effect animation clock, or
//                        sign = editor preview           +/- ice blur radius
//   gridColor.xyz        grid line colour                free (mirror: rim/pulse)
//   gridColor.w          grid line opacity               modelDrawMarkerAlpha
//   textureOptions.y     procedural texture handle       editor highlight enum
//   textureOptions.z     specular strength               specular strength
//   textureOptions.w     procedural flip-V flag          alpha selection
//   shadowOptions.w      grid line width                 overlay tint, 0 to 1
//   normalAndAmbientRed  face normal in xyz              overlay color in xyz
//
// materialOptions.y is the pair worth knowing about. gridMask() rejects a draw
// whose grid cell size is not positive, and every model with a scrolling
// material writes a non-zero scroll offset into that lane - so the only thing
// standing between an animated model and a grid overlay drawn across it is that
// gridMask() checks the grid alpha first and the marker is negative. Mirror
// energy models do not carry the marker, and are safe only because they are
// routed to a fragment shader that has no gridMask() at all. Neither of those is
// something to rely on twice: a lane added here should get its own slot rather
// than a third claimant.
struct GpuDrawInstance {
    // Four **world-space** corners for a quad, or the four columns of
    // worldFromModel for a mesh. Before C1 these were clip-space corners and
    // a baked clipFromModel, which is why the vertex shaders had nothing to
    // transform and nothing to report a world position from.
    //
    // Sun-shadow quads and the point-shadow fallback carry clip-space corners.
    // Batched point-shadow quads carry world-space corners and project them in
    // the vertex shader so all six cube faces can reuse one instance range.
    std::array<Vec4, 4> vertices;
    // Sixty-four bytes of per-draw space, claimed by one pass at a time.
    //
    // Water uses all four for its border and ripple parameters. Model draws
    // use passData[0].x for the base index of their material range and y for
    // mixed-material back-face rejection. z selects a linked-object aura in
    // mirror_energy.frag, and says in triangle.frag how far a unit has turned
    // to light. w selects authored plate energy, and passData[1].x carries the
    // clock of either independently of the editor-preview dither marker.
    // Native floating ground instead uses passData[1] as debris animation
    // data: simulation seconds, stable instance seed, enabled flag, reserved.
    // Energy quads instead use w = +1 for mirror ribbons or -1 for gates, with
    // passData[1].xyz carrying beam length, width relative to the halo, and
    // flow speed. Mirror ghost models keep w zero.
    // Flame-stream quads use passData[0] for time, cumulative path offset,
    // segment length and stable turbulence seed; they sample no texture.
    // Nine-sliced textured quads use the
    // two-lane contract in NineSlice.hpp: source borders in passData[0] and
    // target extent/scale in passData[1]. Ground splats carry
    // normal handle pairs (0,2)/(1,3) in passData[0].xy, ORM pairs in zw,
    // and albedo handles (2,3) in passData[2].w. Pairs use 12 bits each as an
    // exact float integer; see packGroundTextureHandles in SceneDrawLanes.hpp.
    // The scene's specular strength is in passData[1].x. The full-screen SSAO pass uses this
    // block for clipFromView while `vertices` carries its inverse; `color`
    // carries its physical sampling controls and `normalAndAmbientRed` carries
    // the half-resolution extent plus bilateral thresholds.
    //
    // These used to be a shadow-space copy of the corners above, pushed on
    // every scene draw - the frame's sun transform, restated once per face.
    // SceneFrameUniform::shadowFromWorld covers all of them at once now, so
    // the block is no longer full. Water is the one pass that claims the
    // slot, for its border and ripple parameters; it had already been
    // squatting here, which is what the handoff meant about passes reusing
    // slots another path "leaves free".
    //
    // What outlines an occluded object says in passData[3] when it shows. The
    // GPU writes the samples it counted into the same lane of other entries.
    // See OccludedObject.glsl.
    std::array<Vec4, 4> passData;
    Vec4 color;
    Vec4 normalAndAmbientRed;
    Vec4 sunDirectionAndAmbientGreen;
    Vec4 sunRadianceAndAmbientBlue;
    Vec4 shadowOptions;
    Vec4 materialOptions;
    Vec4 gridColor;
    Vec4 textureOptions;
};

static_assert(sizeof(GpuDrawInstance) == 256);

// How many draws one frame may record. Quads dominate: a tile emits up to
// five faces, and particles, the grid overlay and the UI all take an entry
// too. Four per tile of capacity is roughly thirty times what a real board
// produces, and the buffer is host-visible, so this is the knob to turn if
// "Draw instance buffer is exhausted" ever appears.
inline constexpr uint32_t maxDrawInstancesPerFrame =
    RenderFrameData::tileCapacity * 4;

// The last entry of each frame's range, kept back and never handed out.
//
// A frame that wants more draws than the buffer holds is a content condition -
// a board with far more on screen than the capacity was sized for - not a
// device fault, and it used to throw a plain runtime_error from inside
// recording. Nothing caught that: it unwound the frame loop and reached main's
// fatal handler, so an over-full board closed the game.
//
// An overflowing draw is pointed here instead. The slot is zeroed when the
// buffer is created and never written again, and four identical zero corners
// make two zero-area triangles, so the draw rasterizes nothing. That makes the
// degradation safe without the recorder having to check a sentinel at ten call
// sites: a dropped draw costs a draw call and disappears, rather than
// corrupting the run it was part of.
inline constexpr uint32_t drawInstanceDiscardSlot =
    maxDrawInstancesPerFrame - 1;

// The discard slot covers a draw of ONE instance. A draw of several addresses
// first .. first + count - 1, so it must stop where the real entries stop:
// past them lie the other frame's entries and then the end of the buffer.
//
// Entries are handed out in order, so of a run of `requested` writes the first
// `available` receive consecutive real entries and every later one receives
// the discard slot. This is how many of them one instanced draw may cover.
[[nodiscard]] constexpr uint32_t contiguousDrawInstances(
    uint64_t requested,
    uint32_t available) noexcept
{
    return requested < available
        ? static_cast<uint32_t>(requested)
        : available;
}

// A point-light batch may borrow the ordinary instance buffer only when the
// batch and the recorder's conservative reserve both fit. Spell this without
// addition so even adversarial counts cannot wrap before the comparison.
[[nodiscard]] constexpr bool pointShadowBatchFitsDrawInstances(
    uint64_t required,
    uint64_t available,
    uint64_t ordinaryReserve) noexcept
{
    return required <= available &&
        ordinaryReserve <= available - required;
}

// One glTF material, in the exact std430 form the shaders read. Every member
// is one aligned 16-byte lane; the offset assertions below are the CPU side of
// the ABI contract mirrored by Material in triangle.frag.glsl and
// mirror_energy.frag.glsl.
struct alignas(16) GpuMaterial {
    // rgb is the base colour factor, a multiplied over whatever the base
    // colour texture supplies; a is the material's opacity.
    Vec4 baseColorFactor { 1.0f, 1.0f, 1.0f, 1.0f };
    // rgb emissive factor, w metallic.
    Vec4 emissiveAndMetallic {};
    // x roughness, y normal scale, z occlusion strength, w alpha cutoff.
    Vec4 materialScalars { 1.0f, 1.0f, 1.0f, 0.5f };
    // One-based handles: x base colour, y normal, z metallic-roughness,
    // w emissive. Zero means that map is absent.
    GpuMaterialUint4 primaryTextureHandles {};
    // x is the one-based occlusion handle; yzw are reserved and remain zero.
    GpuMaterialUint4 occlusionTextureAndPadding {};
    // UV selections: x base colour, y normal, z metallic-roughness, w emissive.
    GpuMaterialUint4 textureUvSets {};
    // x occlusion UV, y alpha mode (0 opaque, 1 mask, 2 blend),
    // z PrimitiveMaterialFlag bits, w double-sided (0 false, 1 true).
    GpuMaterialUint4 materialState {};
};

static_assert(std::is_standard_layout_v<GpuMaterial>);
static_assert(alignof(GpuMaterial) == 16);
static_assert(offsetof(GpuMaterial, baseColorFactor) == 0);
static_assert(offsetof(GpuMaterial, emissiveAndMetallic) == 16);
static_assert(offsetof(GpuMaterial, materialScalars) == 32);
static_assert(offsetof(GpuMaterial, primaryTextureHandles) == 48);
static_assert(offsetof(GpuMaterial, occlusionTextureAndPadding) == 64);
static_assert(offsetof(GpuMaterial, textureUvSets) == 80);
static_assert(offsetof(GpuMaterial, materialState) == 96);
static_assert(sizeof(GpuMaterial) == 112);

struct MeshMaterial;

// Pure CPU-to-GPU conversion, kept public so the material ABI can be tested
// without constructing Vulkan resources.
[[nodiscard]] GpuMaterial gpuMaterialFrom(const MeshMaterial& material);

// Models claim contiguous material ranges until their last frame retires.
// All four ground profiles plus the rest of the authored catalog require 2273
// entries including the fallback and attachments. Keep room for editor imports
// and retired ranges; GroundTileGeometryTests checks the full catalog fits.
inline constexpr uint32_t maxModelMaterials = 4096;

// Which entry of the draw-instance buffer a draw should read. Only the
// skinned-model pipeline needs it: gl_InstanceIndex is already spoken for
// there, indexing the skinning palette. Everything else gets its entry from
// gl_InstanceIndex via firstInstance, which is also what makes batching work.
struct DrawInstanceIndexPushConstants {
    uint32_t drawInstance = 0;
    uint32_t padding[3] {};
};

} // namespace sokoban
