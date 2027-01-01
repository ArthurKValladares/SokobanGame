#include "engine/render/SceneRecordingSession.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/GroundDebris.hpp"
#include "engine/render/GroundRimGeometry.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <algorithm>

namespace sokoban {
namespace {

// A model draw passes its authored material mode straight through, so the
// first three DrawMaterialMode values have to keep agreeing with the manifest
// enum. Nothing else forces that: they are declared in different headers for
// different reasons.
static_assert(static_cast<uint32_t>(DrawMaterialMode::Untextured)
    == static_cast<uint32_t>(ModelMaterialMode::Untextured));
static_assert(static_cast<uint32_t>(DrawMaterialMode::ManifestTexture)
    == static_cast<uint32_t>(ModelMaterialMode::SingleTexture));
static_assert(static_cast<uint32_t>(DrawMaterialMode::GltfMaterial)
    == static_cast<uint32_t>(ModelMaterialMode::PrimitiveMaterials));

[[nodiscard]] constexpr bool isEnergy(RenderSurfaceEffect effect)
{
    return effect == RenderSurfaceEffect::MirrorEnergy ||
        effect == RenderSurfaceEffect::LinkedObjectAura;
}

[[nodiscard]] RenderPipeline modelPipeline(bool energy, bool opaque, bool skinned)
{
    if (energy) {
        return skinned ? RenderPipeline::SkinnedMirrorEnergyModel
                       : RenderPipeline::MirrorEnergyModel;
    }
    if (opaque) {
        return skinned ? RenderPipeline::SkinnedModelOpaque : RenderPipeline::ModelOpaque;
    }
    return skinned ? RenderPipeline::SkinnedModel : RenderPipeline::Model;
}

// Distance of the model's centre along the camera's forward axis.
[[nodiscard]] float modelViewDepth(const IsoRenderLayout& layout, const RenderFrameData::Tile& tile)
{
    const ModelTransformPoints points = IsoScenePreparer::modelTransformPoints(tile);
    const Vec3 center = (points.xPoint + points.yPoint + points.zPoint - points.origin) * 0.5f;
    return dot(center - layout.cameraPosition, layout.cameraForward);
}

} // namespace

std::array<Vec4, 2> groundRimLanes(const RenderFrameData::Tile& tile)
{
    return {
        Vec4 { tile.groundRimWidth, tile.groundRimDepth, GroundRimProfile {}.bodyBand,
            static_cast<float>(tile.groundRimSides) },
        Vec4 { static_cast<float>(tile.groundRimConcaveCorners), tile.position.x,
            tile.position.y, 0.0f },
    };
}

Aabb modelWorldBounds(const RenderFrameData::Tile& tile, Aabb modelBounds)
{
    if (!modelBounds.valid()) {
        return {};
    }
    if (hasAnimatedGroundDebris(tile)) {
        const Vec3 margin { groundDebrisHorizontalAmplitude, groundDebrisHorizontalAmplitude,
            groundDebrisVerticalAmplitude };
        modelBounds.minimum -= margin;
        modelBounds.maximum += margin;
    }
    const ModelTransformPoints points = IsoScenePreparer::modelTransformPoints(tile);
    Aabb result;
    for (const Vec3 corner : corners(modelBounds)) {
        result = expand(result, points.place(corner));
    }
    return result;
}

void SceneRecordingSession::drawModels(const ScenePass& pass)
{
    const GpuPhase phase(*this, VulkanGpuPhase::SceneModels, pass.timed && pass.opaque);
    Scratch& scratch = *recorder_.scratch_;
    if (!recorder_.scratchReuseEnabled_) {
        scratch = {};
    }
    if (pass.opaque) {
        drawOpaqueModels(pass, scratch);
    } else {
        drawTranslucentModels(pass, scratch);
    }
    stats_.recorderScratchCapacityBytes =
        std::max(stats_.recorderScratchCapacityBytes, scratch.capacityBytes());
}

// Sorted, so that copies of one mesh go out as one draw.
void SceneRecordingSession::drawOpaqueModels(const ScenePass& pass, Scratch& scratch)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const std::vector<std::size_t>& tileIndices = pass.scene.prepared.opaqueModelIndices;
    std::vector<ModelDraw>& draws = scratch.modelDraws;
    std::vector<OpaqueDrawSortItem>& items = scratch.orderedModelDraws;
    std::vector<OpaqueDrawBatch>& batches = scratch.modelBatches;
    clearAndReserveScratch(draws, tileIndices.size());
    clearAndReserveScratch(items, tileIndices.size());
    clearAndReserveScratch(batches, tileIndices.size());
    for (const std::size_t tileIndex : tileIndices) {
        const Tile& tile = frame.tiles[tileIndex];
        const std::optional<ModelDraw> draw = solidModelDraw(frame, tile);
        if (!draw) {
            continue;
        }
        items.push_back({
            .key = {
                .outlined = !configuration_.wireframeEnabled && hasInteractionOutline(tile),
                .pipeline = static_cast<uint32_t>(draw->pipeline),
                .mesh = tile.model.value,
                .geometryVariant = draw->mesh.groundSideMask,
            },
            .drawIndex = draws.size(),
            .instancable = !draw->mesh.skinned,
        });
        draws.push_back(*draw);
    }
    sortOpaqueDraws(items, batches);

    // Opaque scenery already occludes the hulls. Draw the outlined surfaces
    // over them so thin or overlapping faces cover any fragments that the
    // expanded hull projects into the interior.
    bool outlinesDrawn = false;
    const auto drawOutlines = [&] {
        if (!outlinesDrawn) {
            drawInteractionOutlines(pass, OutlinePass::OpaqueMeshes);
            outlinesDrawn = true;
        }
    };
    for (const OpaqueDrawBatch& batch : batches) {
        const std::span copies = std::span(items).subspan(batch.firstItem, batch.itemCount);
        const ModelDraw& draw = draws[copies.front().drawIndex];
        if (copies.front().key.outlined) {
            drawOutlines();
        }
        bindPipeline(draw.pipeline);
        setDrawState(modelState(draw, true));
        if (copies.size() == 1) {
            drawModel(draw.mesh, writeDrawInstance(draw.constants));
            continue;
        }
        // One instanced draw addresses consecutive entries. When the frame
        // runs out inside the batch, the copies past the last real entry are
        // written to the discard slot, which is not consecutive with them: the
        // draw covers only what fits. Every copy is still written so each
        // dropped one is counted.
        const uint32_t count =
            contiguousDrawInstances(copies.size(), models_.availableDrawInstances());
        std::optional<uint32_t> first;
        for (const OpaqueDrawSortItem& copy : copies) {
            const uint32_t instance = writeDrawInstance(draws[copy.drawIndex].constants);
            first = first.value_or(instance);
        }
        if (count != 0) {
            drawModelInstances(draw.mesh, *first, count);
        }
    }
    // Pick-only hulls can be present without a matching surface draw.
    drawOutlines();
}

// Back to front, and one at a time: each blends over those behind it.
void SceneRecordingSession::drawTranslucentModels(const ScenePass& pass, Scratch& scratch)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    std::vector<Scratch::ModelCandidate>& candidates = scratch.modelCandidates;
    clearAndReserveScratch(
        candidates, scene.translucentModelIndices.size() + scene.opaqueModelIndices.size());
    const auto add = [&](std::size_t tileIndex, MaterialAlphaSelection selection) {
        const Tile& tile = frame.tiles[tileIndex];
        if (models_.tileReadyForDraw(tile, frameIndex_)) {
            candidates.push_back({
                .tile = &tile,
                .alphaSelection = selection,
                .depth = modelViewDepth(scene.isoLayout, tile),
                .sourceOrder = candidates.size(),
            });
        }
    };
    for (const std::size_t tileIndex : scene.translucentModelIndices) {
        if (pass.draws(shownEffect(frame.tiles[tileIndex]) == RenderSurfaceEffect::MirrorEnergy)) {
            add(tileIndex, MaterialAlphaSelection::All);
        }
    }
    if (pass.content != SceneContent::MirrorPreviewOnly) {
        for (const std::size_t tileIndex : scene.opaqueModelIndices) {
            if (models_.materialForModel(frame.tiles[tileIndex].model).policy.hasBlend) {
                add(tileIndex, MaterialAlphaSelection::BlendOnly);
            }
        }
    }
    // The ordinal keeps ties in scene order without stable_sort's temporary
    // allocation.
    std::ranges::sort(candidates, [](const auto& left, const auto& right) {
        return left.depth != right.depth ? left.depth > right.depth
                                         : left.sourceOrder < right.sourceOrder;
    });
    for (const Scratch::ModelCandidate& candidate : candidates) {
        const ModelDraw draw = modelDraw(frame, *candidate.tile, candidate.alphaSelection, false);
        // A ghost hides what lies behind it, but not the fog it is replayed
        // over.
        const bool writesDepth = draw.mirrorGhost && pass.content != SceneContent::MirrorPreviewOnly;
        bindPipeline(draw.pipeline);
        DrawState state = modelState(draw, writesDepth && !candidate.tile->seenThroughWalls);
        state.depthTest = !candidate.tile->seenThroughWalls;
        setDrawState(state);
        drawModel(draw.mesh, writeDrawInstance(draw.constants));
    }
}

// The same pose and material were drawn in the opaque pass. Replacing just
// these visible pixels keeps the target readable through fire, while the
// existing depth still hides it behind foreground scenery.
void SceneRecordingSession::drawFlameForegroundModels(const ScenePass& pass)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record flame foreground");
    const RenderFrameData& frame = pass.scene.frameData;
    for (const std::size_t tileIndex : pass.scene.prepared.opaqueModelIndices) {
        const Tile& tile = frame.tiles[tileIndex];
        // Replaying a blended target would accumulate its opacity twice. Only
        // solid surfaces can replace the fire under their silhouette.
        if (!tile.flameForeground || tile.color.w < 1.0f || isEnergy(tile.effect)) {
            continue;
        }
        if (const std::optional<ModelDraw> draw = solidModelDraw(frame, tile)) {
            bindPipeline(draw->pipeline);
            setDrawState(modelState(*draw, false));
            drawModel(draw->mesh, writeDrawInstance(draw->constants));
        }
    }
}

// The part of a model that hides what is behind it, once it can be drawn.
std::optional<SceneRecordingSession::ModelDraw> SceneRecordingSession::solidModelDraw(
    const RenderFrameData& frame, const Tile& tile) const
{
    const ModelMaterialPolicy policy = models_.materialForModel(tile.model).policy;
    if (!policy.hasOpaqueOrMask || !models_.tileReadyForDraw(tile, frameIndex_)) {
        return std::nullopt;
    }
    return modelDraw(frame, tile, policy.hasBlend ? MaterialAlphaSelection::OpaqueAndMask
                                                  : MaterialAlphaSelection::All, true);
}

SceneRecordingSession::ModelDraw SceneRecordingSession::modelDraw(
    const RenderFrameData& frame,
    const Tile& tile,
    MaterialAlphaSelection alphaSelection,
    bool opaquePass) const
{
    const RenderSurfaceEffect effect = shownEffect(tile);
    const VulkanModelResources::MaterialBinding material = models_.materialForModel(tile.model);
    ModelDraw draw {
        .mesh = models_.meshForTile(tile, frameIndex_),
        .constants = modelConstants(tile, frame, material, alphaSelection),
        .materialPolicy = material.policy,
        .mirrorGhost = effect == RenderSurfaceEffect::MirrorEnergy,
    };
    // Everything in the opaque pass with a full-alpha tint skips the blend
    // unit.
    draw.pipeline = modelPipeline(isEnergy(effect),
        opaquePass && draw.constants.color.w >= 1.0f, draw.mesh.skinned);
    return draw;
}

// Front faces are CLOCKWISE here, not counter-clockwise.
//
// glTF authors front faces counter-clockwise, and nothing between object
// space and clip space reverses that: the camera basis is right-handed
// (cameraRight x cameraUp == cameraForward), projectIsoPointToClip applies no
// sign flip to x or y, and decoration scale is clamped positive so no instance
// carries a mirrored transform. What does reverse it is the scene pass
// viewport, which has a negative height to put +Y up in Vulkan's Y-down NDC. A
// negative viewport height flips the winding the rasterizer sees, so a
// counter-clockwise mesh arrives clockwise. Culling BACK against a
// counter-clockwise front face discards the outside of every mesh and keeps
// the inside, which is exactly the "hollow model" symptom.
//
// Front-face classification is shader input even when culling is off. In
// particular, double-sided glTF materials reverse their normals on
// !gl_FrontFacing.
//
// Wireframe opts out of culling entirely: seeing through geometry is the
// whole point of that mode. A model containing a double-sided material also
// disables whole-draw culling; the fragment shaders then discard back faces
// only for single-sided primitives in that mixed mesh.
SceneRecordingSession::DrawState SceneRecordingSession::modelState(
    const ModelDraw& draw, bool writesDepth) const
{
    const ModelRasterPolicy raster = modelRasterPolicy(configuration_.modelBackfaceCulling,
        configuration_.wireframeEnabled, draw.materialPolicy);
    return {
        .cullMode = static_cast<VkCullModeFlags>(
            raster.cullBackFaces ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE),
        .frontFace = raster.clockwiseFrontFace
            ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .depthWrite = writesDepth,
    };
}

// A model's constants are entirely about the model: where it is in the world
// and what it is made of. Where it lands on screen, and where the sun sees it,
// are the frame's business and live in the uniform buffer.
GpuDrawInstance SceneRecordingSession::modelConstants(
    const Tile& tile,
    const RenderFrameData& frame,
    const VulkanModelResources::MaterialBinding& material,
    MaterialAlphaSelection alphaSelection) const
{
    using Highlight = RenderFrameData::EditorDecorationHighlight;
    const Lighting& lighting = frame.lighting;
    const float seconds = frame.effectAnimationTimeSeconds;
    const SunAmbientLanes light = sunAmbientLanes(lighting);
    const RenderSurfaceEffect effect = shownEffect(tile);
    const bool aura = effect == RenderSurfaceEffect::LinkedObjectAura;
    const bool plate = effect == RenderSurfaceEffect::PlateEnergy;
    const float highlight = tile.editorDecorationHighlight == Highlight::Selected ? 2.0f
        : tile.editorDecorationHighlight == Highlight::Hovered ? 1.0f : 0.0f;
    // Ground's top tint stays on its splat face. The rock body uses its
    // authored sandstone factors rather than the green top tint.
    const bool ownColors = !tile.isResizePreview &&
        (effect == RenderSurfaceEffect::GroundSplat ||
            (tile.groundTop && effect == RenderSurfaceEffect::Standard));
    const bool rejectsBackFaces = material.policy.hasDoubleSided &&
        configuration_.modelBackfaceCulling && !configuration_.wireframeEnabled;
    const std::array<Vec4, 2> rim = groundRimLanes(tile);
    GpuDrawInstance constants {
        .vertices = IsoScenePreparer::modelWorldTransform(tile),
        // x is the base of the model's material range. y asks the fragment
        // shader to restore single-sided rejection per primitive when a mixed
        // double-sided model has disabled fixed-function culling. w enables
        // authored plate energy; passData[1].x is its clock. z is how far the
        // unit has turned into light, on the same clock. The overlay's color is
        // in normalAndAmbientRed.xyz, as a model brings its own normals, and
        // its strength in shadowOptions.w. Keeping that
        // clock separate preserves the editor preview's negative
        // materialOptions.w dither marker.
        .passData = {
            Vec4 { static_cast<float>(material.materialBase), rejectsBackFaces ? 1.0f : 0.0f,
                aura ? 1.0f : isEnergy(effect) ? 0.0f : tile.ether, plate ? 1.0f : 0.0f },
            hasAnimatedGroundDebris(tile) ? groundDebrisAnimationData(tile, seconds)
                                          : Vec4 { plate || tile.ether > 0.0f ? seconds : 0.0f, 0.0f, 0.0f, 0.0f },
            rim[0],
            rim[1],
        },
        .color = ownColors ? Vec4 { 1.0f, 1.0f, 1.0f, tile.color.w } : tile.color,
        .normalAndAmbientRed = toVec4(tile.overlayColor, light.ambientRed),
        .sunDirectionAndAmbientGreen = light.sunDirectionAndAmbientGreen,
        .sunRadianceAndAmbientBlue = light.sunRadianceAndAmbientBlue,
        .shadowOptions = {
            lighting.shadows.enabled ? 1.0f : 0.0f,
            std::clamp(lighting.shadows.opacity *
                std::clamp(lighting.modelShadowReceive, 0.0f, 1.0f), 0.0f, 1.0f),
            std::max(lighting.shadows.bias, 0.0f),
            tile.overlayTint,
        },
        .materialOptions = {
            tile.blurBehind ? 1.0f : 0.0f,
            tile.beltScrollOffset,
            static_cast<float>(material.textureIndex),
            highlight > 0.0f ? seconds
                : tile.isEditorPreview ? -config::iceBlurRadiusPixels
                                       : config::iceBlurRadiusPixels,
        },
        // The marker is what the fragment stage reads to decide the editor
        // highlight and to keep the grid overlay off.
        .gridColor = { 0.0f, 0.0f, 0.0f, modelDrawMarkerAlpha },
        .textureOptions = {
            shaderValue(tile.isResizePreview ? DrawMaterialMode::ResizePreview
                                             : static_cast<DrawMaterialMode>(material.mode)),
            highlight,
            std::max(lighting.specularStrength, 0.0f),
            // Mixed meshes can share the existing opaque and blended pipelines
            // while each pass keeps its authored modes.
            static_cast<float>(alphaSelection),
        },
    };
    if (isEnergy(effect)) {
        // Energy has pipelines of its own, which read these lanes as the
        // flow, the clock, and the rim and pulse. They look for no marker.
        constants.shadowOptions = { config::mirrorEnergyFlowFrequency,
            config::mirrorEnergyFlowSpeed, config::mirrorEnergyFlowStrength,
            aura ? 0.12f : config::mirrorGhostTextureInfluence };
        constants.materialOptions.w = seconds;
        constants.gridColor = aura
            ? Vec4 { config::linkedObjectAuraRimPower, config::linkedObjectAuraRimStrength,
                  config::linkedObjectAuraWispSpeed, config::linkedObjectAuraWispStrength }
            : Vec4 { config::mirrorGhostRimPower, config::mirrorGhostRimStrength,
                  config::mirrorEnergyPulseSpeed, config::mirrorEnergyPulseStrength };
    }
    return constants;
}

// A static model's copies are its draw instances. A skinned model is one
// draw: gl_InstanceIndex finds its skinning palette there, so the index of its
// parameters is pushed.
void SceneRecordingSession::drawModel(
    const VulkanModelResources::MeshView& mesh, uint32_t instance)
{
    if (mesh.skinned) {
        const DrawInstanceIndexPushConstants index { .drawInstance = instance };
        pushConstants(&index, sizeof(index));
        drawModelInstances(mesh, mesh.firstInstance, 1);
    } else {
        drawModelInstances(mesh, instance, 1);
    }
}

void SceneRecordingSession::drawModelInstances(
    const VulkanModelResources::MeshView& mesh, uint32_t firstInstance, uint32_t count)
{
    bindMesh(mesh.vertexBuffer, mesh.vertexOffset, mesh.indexBuffer, mesh.indexOffset);
    vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, count, 0, 0, firstInstance);
    ++stats_.drawCalls;
    stats_.visibleFaces += mesh.indexCount / 3 * count;
    countGeometry(mesh.indexCount, count);
    if (mesh.groundGeometryVariant) {
        stats_.groundTrianglesBeforeProcessing +=
            uint64_t { mesh.unprocessedIndexCount / 3 } * count;
        stats_.groundTrianglesAfterProcessing += uint64_t { mesh.indexCount / 3 } * count;
    }
}

} // namespace sokoban
