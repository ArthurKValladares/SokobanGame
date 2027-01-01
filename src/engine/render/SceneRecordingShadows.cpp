#include "engine/render/SceneRecordingSession.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/GroundDebris.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/VulkanGroundChunkCache.hpp"
#include "engine/render/VulkanShadowPass.hpp"

#include <algorithm>

namespace sokoban {
namespace {

// One face of the cube a point light sees the board in.
struct CubeFace {
    Vec3 right;
    Vec3 up;
    Vec3 forward;
};
constexpr std::array<CubeFace, 6> cubeFaces { {
    { { 0.0f, 0.0f, -1.0f }, { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
    { { 0.0f, 0.0f, 1.0f }, { 0.0f, -1.0f, 0.0f }, { -1.0f, 0.0f, 0.0f } },
    { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f } },
    { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, -1.0f, 0.0f } },
    { { 1.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
    { { -1.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f } },
} };

[[nodiscard]] Vec4 projectPointShadow(
    const RenderFrameData::PointLight& light, uint32_t cubeFace, Vec3 point)
{
    const CubeFace& face = cubeFaces[cubeFace];
    const Vec3 relative = point - light.position;
    const float depth = dot(relative, face.forward);
    const float nearPlane = config::pointShadowNearPlane;
    const float farPlane = std::max(light.range, nearPlane + 0.001f);
    const float range = farPlane - nearPlane;
    return {
        dot(relative, face.right),
        dot(relative, face.up),
        farPlane / range * depth - farPlane * nearPlane / range,
        depth,
    };
}

template <typename Project>
[[nodiscard]] std::array<Vec4, 4> projectQuad(
    const std::array<Vec3, 4>& corners, Project&& project)
{
    return { project(corners[0]), project(corners[1]), project(corners[2]), project(corners[3]) };
}

} // namespace

void SceneRecordingSession::recordShadowMaps(const SceneInput& scene)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record shadows");
    recordSunShadowMap(scene);
    const std::size_t lightCount = std::min(
        scene.frameData.lighting.pointLightCount, RenderFrameData::pointLightCapacity);
    for (std::size_t lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
        recordPointLightShadow(scene, lightIndex);
    }
    // The descriptor exposes the complete cube array. Even when no point light
    // rendered this frame, every layer must be in its declared shader-read
    // layout before any scene draw can access the descriptor.
    shadowPass_.finishPointShadows(commandBuffer_, stats_);
}

void SceneRecordingSession::recordSunShadowMap(const SceneInput& scene)
{
    shadowPass_.begin(commandBuffer_, stats_);
    // Weather and mist read the map whatever the setting. Cleared, it has
    // everything in the sun.
    if (scene.frameData.lighting.shadows.enabled) {
        drawShadowCasters(scene, scene.prepared.shadowLayout, shadowPass_.sizes().sun);
    }
    shadowPass_.end(commandBuffer_, stats_);
}

// Everything that casts a shadow, seen along parallel rays. The weather sees
// the board from above in the same way.
void SceneRecordingSession::drawShadowCasters(
    const SceneInput& scene, const ShadowRenderLayout& layout, uint32_t mapSize)
{
    const PreparedRenderScene& prepared = scene.prepared;
    beginShadowMap(mapSize);
    drawShadowFaces(prepared, layout);
    drawGroundChunkShadows(prepared, layout);
    for (const std::size_t tileIndex : prepared.shadowModelIndices) {
        const Tile& tile = scene.frameData.tiles[tileIndex];
        if (models_.tileReadyForDraw(tile, frameIndex_)) {
            drawModelShadow(tile, scene.frameData.effectAnimationTimeSeconds, [&](Vec3 point) {
                return IsoScenePreparer::projectShadowPoint(layout, point);
            });
        }
    }
}

// Renders the six cube faces of one point light, or keeps the cached faces
// when nothing that casts into them changed.
void SceneRecordingSession::recordPointLightShadow(
    const SceneInput& scene, std::size_t lightIndex)
{
    const RenderFrameData::PointLight& light = scene.frameData.lighting.pointLights[lightIndex];
    if (!light.castsShadows || light.intensity <= 0.0f ||
        light.range <= config::pointShadowNearPlane) {
        return;
    }
    const std::vector<std::array<Vec3, 4>>& faces = scene.prepared.shadowFaces;
    const PreparedPointShadowCasters& casters = scene.prepared.pointShadowCasters[lightIndex];
    std::vector<PointShadowModelState>& models =
        recorder_.pointShadowModelStateScratch_[lightIndex];
    PointShadowFaceCache& cache = recorder_.pointShadowFaceCache_;
    // A skinned caster moves without its tile saying so.
    const bool skinnedCaster = collectPointShadowModels(scene, light, casters, models);
    const bool cacheable = recorder_.pointShadowCacheEnabled_ && !skinnedCaster;
    if (cacheable && cache.reusable(lightIndex, light, faces, casters.faceIndices, models)) {
        stats_.pointShadowCubeFacesReused += 6;
        return;
    }

    // The quads are written once and drawn into all six faces, where the frame
    // has the draw instances to spare. This is deliberately not required: a
    // light whose batch would eat into the reserve kept for the visible scene,
    // the preview and the UI pushes each quad instead.
    std::optional<uint32_t> firstCasterInstance;
    if (pointShadowBatchFitsDrawInstances(casters.faceIndices.size(),
            models_.availableDrawInstances(), pointShadowDrawInstanceReserve_)) {
        for (const std::size_t faceIndex : casters.faceIndices) {
            const uint32_t instance = writeDrawInstance({
                .vertices = quadVertices(faces[faceIndex], worldSpaceQuad),
            });
            firstCasterInstance = firstCasterInstance.value_or(instance);
        }
    }
    for (uint32_t cubeFace = 0; cubeFace < cubeFaces.size(); ++cubeFace) {
        drawPointShadowFace(scene, lightIndex, cubeFace, models, firstCasterInstance);
    }
    stats_.pointShadowCubeFacesRendered += 6;
    if (cacheable) {
        cache.markRendered(lightIndex, light, faces, casters.faceIndices, models);
    } else {
        cache.invalidate(lightIndex);
    }
}

// Fills `models` with the model casters in range of the light. Returns whether
// any candidate is skinned, which rules out the cache.
bool SceneRecordingSession::collectPointShadowModels(
    const SceneInput& scene,
    const RenderFrameData::PointLight& light,
    const PreparedPointShadowCasters& casters,
    std::vector<PointShadowModelState>& models)
{
    models.clear();
    models.reserve(casters.modelTileIndices.size());
    stats_.pointShadowModelCandidates += static_cast<uint32_t>(casters.modelTileIndices.size());
    bool anySkinned = false;
    for (const std::size_t tileIndex : casters.modelTileIndices) {
        const Tile& tile = scene.frameData.tiles[tileIndex];
        const bool ready = models_.tileReadyForDraw(tile, frameIndex_);
        const bool skinned = models_.modelUsesGpuSkinning(tile.model);
        anySkinned = anySkinned || skinned;
        // Bind-pose bounds are not conservative for skinned motion. Static
        // loaded meshes have exact local bounds and may be transformed into a
        // safe world-space range test.
        if (recorder_.pointShadowCacheEnabled_ && ready && !skinned) {
            const Aabb bounds = modelWorldBounds(tile, models_.boundsForModel(tile.model));
            if (bounds.valid() && !intersects(bounds, Sphere { light.position, light.range })) {
                ++stats_.pointShadowModelsCulled;
                continue;
            }
        }
        ++stats_.pointShadowModelsInRange;
        PointShadowModelState& state = models.emplace_back(PointShadowModelState {
            .tileIndex = tileIndex,
            .tile = tile,
            .ready = ready,
            .groundDebrisAnimation = groundDebrisAnimationData(
                tile, scene.frameData.effectAnimationTimeSeconds),
        });
        if (ready && !skinned) {
            // Neighbour residency/validation can change the selected indices
            // while this tile itself remains ready. Include that effective
            // selection in the exact shadow-cache key.
            state.tile.groundSideMask = models_.meshForTile(tile, frameIndex_).groundSideMask;
        }
    }
    return anySkinned;
}

void SceneRecordingSession::drawPointShadowFace(
    const SceneInput& scene,
    std::size_t lightIndex,
    uint32_t cubeFace,
    const std::vector<PointShadowModelState>& models,
    std::optional<uint32_t> firstCasterInstance)
{
    const RenderFrameData::PointLight& light = scene.frameData.lighting.pointLights[lightIndex];
    const std::vector<std::size_t>& quads =
        scene.prepared.pointShadowCasters[lightIndex].faceIndices;
    const auto project = [&](Vec3 point) { return projectPointShadow(light, cubeFace, point); };
    const auto drawQuads = [&](uint32_t count, uint32_t firstInstance) {
        vkCmdDraw(commandBuffer_, 6, count, 0, firstInstance);
        ++stats_.pointShadowQuadDrawCalls;
        stats_.pointShadowQuadInstances += count;
    };
    shadowPass_.beginPointFace(
        commandBuffer_, static_cast<uint32_t>(lightIndex), cubeFace, stats_);
    beginShadowMap(shadowPass_.sizes().point);
    // passData[0].x tells shadow.vert.glsl where the corners come from.
    if (firstCasterInstance) {
        pushConstants(GpuDrawInstance {
            .vertices = {},
            .passData = { Vec4 { 2.0f, static_cast<float>(lightIndex),
                static_cast<float>(cubeFace), config::pointShadowNearPlane } },
        });
        drawQuads(static_cast<uint32_t>(quads.size()), *firstCasterInstance);
    } else {
        for (const std::size_t faceIndex : quads) {
            pushConstants(GpuDrawInstance {
                .vertices = projectQuad(scene.prepared.shadowFaces[faceIndex], project),
                .passData = { Vec4 { 1.0f, 0.0f, 0.0f, 0.0f } },
            });
            drawQuads(1, 0);
        }
    }
    for (const PointShadowModelState& model : models) {
        if (model.ready) {
            drawModelShadow(
                model.tile, scene.frameData.effectAnimationTimeSeconds, project);
        }
    }
    shadowPass_.endPointFace(commandBuffer_);
}

// Not turned over, unlike the scene's: a shadow map is only ever read by the
// same projection that drew it.
void SceneRecordingSession::beginShadowMap(uint32_t size)
{
    const VkViewport viewport {
        .width = static_cast<float>(size),
        .height = static_cast<float>(size),
        .maxDepth = 1.0f,
    };
    beginGeometry(viewport, wholeArea({ size, size }), {});
    bindPipeline(RenderPipeline::Shadow);
}

// All faces go out as one instanced draw, so it may cover only the entries
// that are really handed out; see contiguousDrawInstances. Faces past them are
// still written, to be counted as dropped.
void SceneRecordingSession::drawShadowFaces(
    const PreparedRenderScene& scene, const ShadowRenderLayout& layout)
{
    const uint32_t count = contiguousDrawInstances(
        scene.shadowFaces.size(), models_.availableDrawInstances());
    std::optional<uint32_t> first;
    for (const std::array<Vec3, 4>& face : scene.shadowFaces) {
        const uint32_t instance = writeDrawInstance({
            .vertices = projectQuad(face, [&](Vec3 point) {
                return IsoScenePreparer::projectShadowPoint(layout, point);
            }),
        });
        first = first.value_or(instance);
    }
    if (count == 0) {
        return;
    }
    pushConstants(GpuDrawInstance {});
    vkCmdDraw(commandBuffer_, 6, count, 0, *first);
    // Counted like the indexed chunk shadows, so that a comparison of the two
    // counts submitted geometry and commands consistently.
    ++stats_.drawCalls;
    countGeometry(6, count);
}

void SceneRecordingSession::drawGroundChunkShadows(
    const PreparedRenderScene& scene, const ShadowRenderLayout& layout)
{
    if (!scene.groundChunks || scene.groundChunkDraws.empty()) {
        return;
    }
    bindPipeline(RenderPipeline::GroundChunkShadow);
    pushConstants(GpuDrawInstance {
        .vertices = matrixColumns(shadowClipFromWorld(layout)),
    });
    for (const PreparedGroundChunkDraw& draw : scene.groundChunkDraws) {
        const auto mesh = groundChunks_.mesh(scene.groundChunks.get(), draw.chunkIndex);
        if (!mesh.buffer) {
            continue;
        }
        bindMesh(mesh.buffer, mesh.vertexOffset, mesh.buffer, mesh.indexOffset);
        vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, 1, 0, 0, 0);
        ++stats_.drawCalls;
        countGeometry(mesh.indexCount);
    }
}

// `project` takes a world point to the clip space of the map being drawn.
template <typename Project>
void SceneRecordingSession::drawModelShadow(
    const Tile& tile, float animationTimeSeconds, Project&& project)
{
    const VulkanModelResources::MeshView mesh = models_.meshForTile(tile, frameIndex_);
    const ModelTransformPoints transform = IsoScenePreparer::modelTransformPoints(tile);
    const Vec4 origin = project(transform.origin);
    bindPipeline(mesh.skinned ? RenderPipeline::SkinnedModelShadow : RenderPipeline::ModelShadow);
    bindMesh(mesh.vertexBuffer, mesh.vertexOffset, mesh.indexBuffer, mesh.indexOffset);
    const std::array<Vec4, 2> rim = groundRimLanes(tile);
    pushConstants(GpuDrawInstance {
        .vertices = {
            project(transform.xPoint) - origin,
            project(transform.yPoint) - origin,
            project(transform.zPoint) - origin,
            origin,
        },
        .passData = {
            Vec4 {}, groundDebrisAnimationData(tile, animationTimeSeconds), rim[0], rim[1] },
    });
    vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, 1, 0, 0, mesh.firstInstance);
    if (mesh.groundGeometryVariant) {
        stats_.groundShadowTrianglesRemoved +=
            (mesh.unprocessedIndexCount - mesh.indexCount) / 3;
    }
}

} // namespace sokoban
