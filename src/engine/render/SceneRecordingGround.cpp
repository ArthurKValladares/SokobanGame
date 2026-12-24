#include "engine/render/SceneRecordingSession.hpp"

#include "engine/GroundBody.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RendererConfig.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/VulkanGroundChunkCache.hpp"
#include "engine/render/WaterConfig.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sokoban {

static_assert(config::textureDescriptorCapacityCeiling <= groundTextureHandleMask);

// A tile's own textures win over those of the region of the overworld it
// lies in, and those over the frame's.
SceneRecordingSession::GroundPaint SceneRecordingSession::groundPaintAt(
    const RenderFrameData& frame,
    GridPosition3 cell,
    const std::optional<GroundSplatTextures>& ownTextures,
    GridPosition ownOrigin)
{
    if (ownTextures) {
        return { &*ownTextures, toVec2(ownOrigin) };
    }
    if (const RenderFrameData::GroundSplatRegion* region = frame.groundSplatRegionAt(cell)) {
        return { &region->textures, toVec2(region->origin) };
    }
    return { &frame.groundSplat, {} };
}

SceneRecordingSession::GroundPaint SceneRecordingSession::groundPaintOf(
    const RenderFrameData& frame, const PreparedIsoFace& face)
{
    const bool body = face.material == PreparedSurfaceMaterial::GroundBody;
    if (!body && face.material != PreparedSurfaceMaterial::GroundSplat) {
        return {};
    }
    const GroundPaint paint =
        groundPaintAt(frame, face.cell, face.groundSplat, face.groundSplatOrigin);
    // The manifest may lack the textures of a top. A body does without.
    return body || paint.textures->valid() ? paint : GroundPaint {};
}

// Ground tops blended from four textures via an RGBA splat map, and the rock
// bodies under them. Lighting, shadowing, grid, and dithering come from the
// same helpers a flat face uses, so they agree by construction. passData
// carries the optional layer data maps, specular strength, the splat map's
// world origin, scratch eligibility, and rim wall coverage or the body's own.
uint32_t SceneRecordingSession::writeGroundFace(
    const RenderFrameData& frame, const PreparedIsoFace& face, const GroundPaint& paint)
{
    const GroundSplatTextures& textures = *paint.textures;
    const Lighting& lighting = frame.lighting;
    const SunAmbientLanes light = sunAmbientLanes(lighting);
    const Vec4 gridColor = face.showGrid ? frame.gridOverlay.color : Vec4 {};
    const Vec2 tile = toVec2(face.cell);
    // Zero says that a map is not there, or not yet.
    const auto handle = [&](RenderTexture texture, bool wanted = true) {
        return wanted && !texture.isNone() && models_.textureReady(texture)
            ? static_cast<float>(texture.value) : 0.0f;
    };
    GpuDrawInstance constants {
        .vertices = quadVertices(face.worldVertices, worldSpaceQuad),
        .passData = {
            Vec4 {
                packGroundTextureHandles(textures.baseNormal, textures.texture2Normal),
                packGroundTextureHandles(textures.detailNormal, textures.texture3Normal),
                packGroundTextureHandles(textures.baseOrm, textures.texture2Orm),
                packGroundTextureHandles(textures.detailOrm, textures.texture3Orm),
            },
            Vec4 {
                std::max(lighting.specularStrength, 0.0f),
                paint.origin.x,
                paint.origin.y,
                face.rockScratchGround ? 1.0f : 0.0f,
            },
        },
        .color = face.color,
        .normalAndAmbientRed = toVec4(face.normal, light.ambientRed),
        .sunDirectionAndAmbientGreen = light.sunDirectionAndAmbientGreen,
        .sunRadianceAndAmbientBlue = light.sunRadianceAndAmbientBlue,
        .shadowOptions = faceShadowOptions(
            lighting, gridColor, frame.gridOverlay.width, face.gridSize),
        .materialOptions = {
            tile.x,
            face.gridSize.x,
            face.gridSize.y,
            face.isEditorPreview ? -config::iceBlurRadiusPixels : config::iceBlurRadiusPixels,
        },
        .gridColor = gridColor,
        .textureOptions = {
            static_cast<float>(textures.base.value),
            static_cast<float>(textures.detail.value),
            static_cast<float>(textures.splatMap.value),
            tile.y,
        },
    };
    const float layers = packGroundTextureHandles(textures.texture2, textures.texture3);
    if (face.material == PreparedSurfaceMaterial::GroundBody) {
        // Without its maps a body is flat and evenly colored.
        constants.passData[2] = {
            handle(textures.rock), handle(textures.rockNormal), handle(textures.rockOrm), layers };
        constants.passData[3] = {
            static_cast<float>(face.groundBodyFlags & ((1U << groundBodyMetShift) - 1U)),
            packGroundRockColor(textures.rockColor),
            handle(textures.rockHeight) +
                65536.0f * static_cast<float>(face.groundBodyFlags >> groundBodyMetShift),
            face.groundBodyBase,
        };
    } else {
        // Without its wall maps a rim keeps the ordinary painted material.
        const std::array<float, 4>& coverage = face.groundRimWallCoverage;
        const bool walls = models_.textureReady(textures.rimWall) &&
            std::ranges::any_of(coverage, [](float share) { return share > 0.0f; });
        constants.passData[2] = {
            handle(textures.rimWall, walls), handle(textures.rimWallNormal, walls),
            handle(textures.rimWallOrm, walls), layers };
        constants.passData[3] = { coverage[0], coverage[1], coverage[2], coverage[3] };
    }
    return writeDrawInstance(constants);
}

// Ground of the overworld that is merged into larger meshes. Each vertex
// finds the entry of its tile by slot.
void SceneRecordingSession::drawGroundChunks(const SceneInput& scene)
{
    const RenderFrameData& frame = scene.frameData;
    const PreparedRenderScene& prepared = scene.prepared;
    if (!prepared.groundChunks || prepared.groundChunkDraws.empty()) {
        return;
    }
    bindPipeline(RenderPipeline::GroundChunkOpaque);
    setDrawState({ .cullMode = VK_CULL_MODE_BACK_BIT, .frontFace = VK_FRONT_FACE_CLOCKWISE });
    for (const PreparedGroundChunkDraw& draw : prepared.groundChunkDraws) {
        const auto mesh = draw.mainSceneVisible
            ? groundChunks_.mesh(prepared.groundChunks.get(), draw.chunkIndex)
            : VulkanGroundChunkCache::MeshView {};
        if (!mesh.buffer) {
            continue;
        }
        // The chunk needs all of its entries consecutively. When they no
        // longer fit it is dropped whole, like any other draw the frame has no
        // entry for; the contiguity check below is then an invariant.
        if (models_.availableDrawInstances() < draw.tileCount) {
            models_.recordDroppedDrawInstances(draw.tileCount);
            continue;
        }
        uint32_t first = 0;
        for (uint32_t slot = 0; slot < draw.tileCount; ++slot) {
            const Tile& tile = frame.tiles[draw.tileIndices[slot]];
            const float top = tile.baseElevation + tile.height;
            const auto [x, y] = tile.position;
            PreparedIsoFace face {
                .worldVertices = { Vec3 { x, y, top }, Vec3 { x + 1, y, top },
                    Vec3 { x + 1, y + 1, top }, Vec3 { x, y + 1, top } },
                .normal = { 0.0f, 0.0f, 1.0f },
                .color = tile.color,
                .cell = tile.cell,
                .showGrid = tile.showGrid,
                .rockScratchGround = tile.groundTop && !tile.cliffWall,
                .gridSize = { 1.0f, 1.0f },
                .material = PreparedSurfaceMaterial::GroundSplat,
            };
            if (tile.groundRimWidth > 0.0f) {
                face.groundRimWallCoverage.fill(1.0f);
            }
            const uint32_t instance = writeGroundFace(frame, face,
                groundPaintAt(frame, tile.cell, tile.groundSplat, tile.groundSplatOrigin));
            if (slot == 0) {
                first = instance;
            } else if (instance != first + slot) {
                throw std::logic_error("Ground chunk instances must be contiguous");
            }
        }
        bindMesh(mesh.buffer, mesh.vertexOffset, mesh.buffer, mesh.indexOffset);
        vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, 1, 0, 0, first);
        ++stats_.drawCalls;
        ++stats_.groundChunkDraws;
        stats_.groundChunkTiles += draw.tileCount;
        stats_.visibleFaces += mesh.indexCount / 3;
        countGeometry(mesh.indexCount);
    }
}

// Water claims every lane: they hold its border and ripple parameters, not
// what the names of GpuDrawInstance's members say.
uint32_t SceneRecordingSession::writeWaterFace(
    const SceneInput& scene, const PreparedIsoFace& face)
{
    const RenderFrameData& frame = scene.frameData;
    const RenderFrameData::WaterRendering& water = frame.waterRendering;
    const RenderFrameData::WaterGridBounds& board = frame.waterGridBounds;
    const IsoRenderLayout& layout = scene.prepared.isoLayout;
    const float mode = water.visualizeCausticsOnly ? 2.0f : 1.0f;

    // The vertex shader only asks whether w is above the clip-space mark, so
    // what a corner adds to it is free to carry its distance from the shore.
    std::array<Vec4, 4> corners = quadVertices(face.worldVertices, worldSpaceQuad);
    for (std::size_t corner = 0; corner < corners.size(); ++corner) {
        corners[corner].w += std::max(face.waterOffshore[corner], 0.0f);
    }
    // All flags remain exact in FP32.
    const auto depthFade = static_cast<uint32_t>(
        std::lround(std::clamp(water.depthFade, 0.0f, 1.0f) * 255.0f));
    const uint32_t flags = (face.shorelineMask & 255U) |
        ((face.streamDirection & 15U) << 8U) |
        ((face.streamBoundaryMask & 15U) << 12U) |
        (depthFade << 16U);
    return writeDrawInstance({
        .vertices = corners,
        .passData = {
            toVec4(config::waterTileBorderColor, config::waterGridLineOpacity),
            Vec4 { config::waterTileBorderWidth, config::waterTileBorderWarpAmplitude,
                config::waterTileBorderWarpFrequency, config::waterTileBorderSpeed },
            Vec4 { static_cast<float>(board.originX), static_cast<float>(board.originY),
                static_cast<float>(board.width), static_cast<float>(board.height) },
            Vec4 { water.primaryRippleOpacity, water.primaryShorelineOpacity,
                water.secondaryShorelineOpacity, water.underwaterCausticStrength },
        },
        .color = face.color,
        .normalAndAmbientRed = { layout.nearestDepth, layout.farthestDepth,
            water.rippleCrestHalfWidth, water.rippleHaloWidth },
        .sunDirectionAndAmbientGreen = { config::waterToneSpatialFrequency,
            config::waterDarkToneMultiplier, config::waterLightToneMultiplier,
            config::waterToneTransitionWidth },
        .sunRadianceAndAmbientBlue = { config::waterToneSpeed, water.rippleHaloStrength,
            water.rippleCrestStrength, water.secondaryRippleThicknessScale },
        .shadowOptions =
            toVec4(config::waterSecondaryRippleColor, water.secondaryRippleOpacity),
        .materialOptions = { water.reflectionStrength, face.gridSize.x, face.gridSize.y,
            face.isEditorPreview ? -mode : mode },
        .gridColor = { face.worldOrigin().x, face.worldOrigin().y,
            frame.waterAnimationTimeSeconds, water.reflectionMaxDistance },
        .textureOptions = { water.rippleSpatialFrequency, water.rippleSpeed,
            water.refractionStrength, static_cast<float>(flags) },
    });
}

} // namespace sokoban
