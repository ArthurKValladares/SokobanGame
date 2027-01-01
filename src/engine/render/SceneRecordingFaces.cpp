#include "engine/render/SceneRecordingSession.hpp"

#include "engine/GroundBody.hpp"
#include "engine/Profiler.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/NineSlice.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/SongAreaConfig.hpp"

#include <algorithm>

namespace sokoban {
namespace {

// `painted` faces have the textures of a ground set. Without them ground is
// drawn like any flat tile.
[[nodiscard]] RenderPipeline facePipeline(
    PreparedSurfaceMaterial material, bool painted, bool opaque)
{
    switch (material) {
    case PreparedSurfaceMaterial::Water:
        return RenderPipeline::Water;
    case PreparedSurfaceMaterial::MirrorEnergy:
    case PreparedSurfaceMaterial::GateEnergy:
    case PreparedSurfaceMaterial::EnemyGateEnergy:
    case PreparedSurfaceMaterial::LinkedObjectAura:
        return RenderPipeline::MirrorEnergy;
    case PreparedSurfaceMaterial::PortalEnergy:
    case PreparedSurfaceMaterial::PortalBeam:
        return RenderPipeline::PortalEnergy;
    case PreparedSurfaceMaterial::SongCarpet:
    case PreparedSurfaceMaterial::SongSheet:
    case PreparedSurfaceMaterial::SongVeil:
        return RenderPipeline::SongArea;
    case PreparedSurfaceMaterial::GroundBody:
        return opaque ? RenderPipeline::GroundBodyOpaque : RenderPipeline::GroundBody;
    case PreparedSurfaceMaterial::GroundSplat:
        if (painted) {
            return opaque ? RenderPipeline::GroundSplatOpaque : RenderPipeline::GroundSplat;
        }
        break;
    case PreparedSurfaceMaterial::ResizePreview:
    case PreparedSurfaceMaterial::Standard:
        break;
    }
    return opaque ? RenderPipeline::SceneOpaque : RenderPipeline::Scene;
}

[[nodiscard]] GpuDrawInstance portalFace(const PreparedIsoFace& face, float seconds)
{
    const PortalDrawMode mode = face.material == PreparedSurfaceMaterial::PortalBeam
        ? PortalDrawMode::Beam : PortalDrawMode::Opening;
    return {
        .vertices = quadVertices(face.worldVertices, worldSpaceQuad),
        .passData = { Vec4 { shaderValue(mode), 0.0f, 0.0f, 0.0f } },
        .color = face.color,
        .normalAndAmbientRed = toVec4(face.normal, 0.0f),
        .materialOptions = { 0.0f, 1.0f, 1.0f, seconds },
    };
}

// See song_area.frag.glsl for what the lanes hold.
[[nodiscard]] GpuDrawInstance songFace(const PreparedIsoFace& face, float seconds)
{
    const std::array<Vec3, 4>& corners = face.worldVertices;
    const bool carpet = face.material == PreparedSurfaceMaterial::SongCarpet;
    const bool sheet = face.material == PreparedSurfaceMaterial::SongSheet;
    return {
        .vertices = quadVertices(corners, worldSpaceQuad),
        .passData = {
            Vec4 { carpet ? 0.0f : sheet ? 1.0f : 2.0f, config::songCornerRadius, face.gridSize.x, face.gridSize.y },
            carpet ? Vec4 { distance(corners[1], corners[0]), distance(corners[3], corners[0]), 0.0f, 0.0f }
                   : Vec4 { sheet ? config::songSheetHeight : config::songVeilDepth, config::songBorderLength, 0.0f, 0.0f },
        },
        .color = face.color,
        .normalAndAmbientRed = toVec4(face.normal, 0.0f),
        .materialOptions = { 0.0f, 1.0f, 1.0f, seconds },
    };
}

// The beams and ghosts of mirrors, the fields of gates and the glow round a
// linked object.
[[nodiscard]] GpuDrawInstance energyFace(const PreparedIsoFace& face, float seconds)
{
    const std::array<Vec3, 4>& corners = face.worldVertices;
    const bool aura = face.material == PreparedSurfaceMaterial::LinkedObjectAura;
    const float kind = aura ? 0.0f
        : face.material == PreparedSurfaceMaterial::MirrorEnergy ? 1.0f
        : face.material == PreparedSurfaceMaterial::EnemyGateEnergy ? -2.0f : -1.0f;
    return {
        .vertices = quadVertices(corners, worldSpaceQuad),
        .passData = {
            Vec4 { 0.0f, 0.0f, aura ? 1.0f : 0.0f, kind },
            // Gate faces use their size to distinguish a rail from the field.
            kind < 0.0f ? Vec4 { face.gridSize.x, face.gridSize.y, 0.0f, 0.0f }
                        : Vec4 { distance(corners[1], corners[0]),
                              distance(corners[3], corners[0]) / config::mirrorBeamHaloWidth,
                              config::mirrorBeamFlowSpeed, 0.0f },
        },
        .color = face.color,
        .normalAndAmbientRed = toVec4(face.normal, 0.0f),
        .shadowOptions = aura ? Vec4 { 0.0f, 0.0f, 0.0f, 0.12f }
                              : Vec4 { 0.12f, 5.0f, 0.10f, 0.38f },
        .materialOptions = { 0.0f, 1.0f, 1.0f, seconds },
        .gridColor = aura
            ? Vec4 { config::linkedObjectAuraRimPower, config::linkedObjectAuraRimStrength,
                  config::linkedObjectAuraWispSpeed, config::linkedObjectAuraWispStrength }
            : Vec4 { 2.2f, 1.45f, 3.4f, 0.16f },
    };
}

// A lit face of one color.
[[nodiscard]] GpuDrawInstance flatFace(const RenderFrameData& frame, const PreparedIsoFace& face)
{
    const SunAmbientLanes light = sunAmbientLanes(frame.lighting);
    const Vec4 gridColor = face.showGrid ? frame.gridOverlay.color : Vec4 {};
    const DrawMaterialMode mode = face.material == PreparedSurfaceMaterial::ResizePreview
        ? DrawMaterialMode::ResizePreview : DrawMaterialMode::Untextured;
    return {
        .vertices = quadVertices(face.worldVertices, worldSpaceQuad),
        .passData = { Vec4 {}, Vec4 {}, Vec4 {},
            Vec4 { 0.0f, 0.0f, 0.0f, face.groundRimSurface ? 1.0f : 0.0f } },
        .color = face.color,
        .normalAndAmbientRed = toVec4(face.normal, light.ambientRed),
        .sunDirectionAndAmbientGreen = light.sunDirectionAndAmbientGreen,
        .sunRadianceAndAmbientBlue = light.sunRadianceAndAmbientBlue,
        .shadowOptions = faceShadowOptions(
            frame.lighting, gridColor, frame.gridOverlay.width, face.gridSize),
        .materialOptions = {
            face.blurBehind ? 1.0f : 0.0f,
            face.gridSize.x,
            face.gridSize.y,
            face.isEditorPreview ? -config::iceBlurRadiusPixels : config::iceBlurRadiusPixels,
        },
        .gridColor = gridColor,
        .textureOptions = {
            shaderValue(mode), 0.0f, std::max(frame.lighting.specularStrength, 0.0f), 0.0f },
    };
}

} // namespace

// The 2D board. Its tiles are placed in clip space already and unlit.
void SceneRecordingSession::drawTopDownTiles(const ScenePass& pass)
{
    const TileRenderLayout& layout = pass.scene.prepared.tileLayout;
    bindPipeline(RenderPipeline::Scene);
    setDrawState({ .depthWrite = pass.opaque });
    QuadRun run(*this);
    for (const Tile& tile : pass.scene.frameData.tiles) {
        if (pass.draws(tile.effect == RenderSurfaceEffect::MirrorEnergy)) {
            run.add(writeFlatRect(layout, tile.position, tile.position + tile.size, tile.color));
        }
    }
    run.flush();
    if (pass.opaque) {
        drawTopDownGridOverlay(pass.scene);
    }
}

void SceneRecordingSession::drawTopDownGridOverlay(const SceneInput& scene)
{
    const RenderFrameData& frame = scene.frameData;
    const TileRenderLayout& layout = scene.prepared.tileLayout;
    if (frame.boardWidth == 0 || frame.boardHeight == 0 || frame.gridOverlay.color.w <= 0.0f) {
        return;
    }
    const float tilePixels = std::max(
        layout.tileSize.x * toVec2(swapchain_.renderExtent()).x * 0.5f, 0.001f);
    const float halfWidth =
        std::clamp(frame.gridOverlay.width / tilePixels, 0.0f, 0.5f) * 0.5f;
    if (halfWidth <= 0.0f) {
        return;
    }
    const Vec2 board {
        static_cast<float>(frame.boardWidth), static_cast<float>(frame.boardHeight) };
    setDrawState({ .depthWrite = false });
    QuadRun run(*this);
    // Lines are centered on the edges between tiles, and cut at the board's.
    for (uint32_t column = 0; column <= frame.boardWidth; ++column) {
        const float center = static_cast<float>(column);
        run.add(writeFlatRect(layout, { std::max(center - halfWidth, 0.0f), 0.0f },
            { std::min(center + halfWidth, board.x), board.y }, frame.gridOverlay.color));
    }
    for (uint32_t row = 0; row <= frame.boardHeight; ++row) {
        const float center = static_cast<float>(row);
        run.add(writeFlatRect(layout, { 0.0f, std::max(center - halfWidth, 0.0f) },
            { board.x, std::min(center + halfWidth, board.y) }, frame.gridOverlay.color));
    }
    run.flush();
}

// A rectangle of the 2D board, given in tiles.
uint32_t SceneRecordingSession::writeFlatRect(
    const TileRenderLayout& layout, Vec2 minimum, Vec2 maximum, Vec4 color)
{
    const auto placed = [&](float x, float y) {
        return Vec3 { layout.boardBottomLeft.x + x * layout.tileSize.x,
            layout.boardBottomLeft.y + y * layout.tileSize.y, 0.0f };
    };
    return writeFlatQuad({
        placed(minimum.x, minimum.y), placed(maximum.x, minimum.y),
        placed(maximum.x, maximum.y), placed(minimum.x, maximum.y),
    }, color);
}

// One color, unlit, at corners that are in clip space already.
uint32_t SceneRecordingSession::writeFlatQuad(
    const std::array<Vec3, 4>& clipCorners, Vec4 color)
{
    countQuad();
    return writeDrawInstance({
        .vertices = quadVertices(clipCorners, clipSpaceQuad),
        .passData = {},
        .color = color,
        .textureOptions = { shaderValue(DrawMaterialMode::Untextured), 0.0f, 0.0f, 0.0f },
    });
}

// The faces of one pass in prepared order. Ground chunks go first in the
// opaque pass.
//
// The whole pass stays on LESS_OR_EQUAL, deliberately.
//
// LESS is the textbook compare op for a front-to-back opaque pass and it was
// tried here. It is the wrong trade for this renderer, because
// projectIsoPoint clamps z to [0, 1] instead of clipping: anything that lands
// on the far plane arrives at exactly 1.0, and the depth buffer is cleared to
// exactly 1.0. Under LESS such a surface does not degrade, it vanishes - an
// entire row of tiles at a time, with nothing on screen to say why. Under
// LESS_OR_EQUAL it still draws.
//
// What made surfaces land on the far plane at all is fixed at the source, in
// isoLayoutFor: the depth range now covers every drawn tile rather than
// only the ones that frame the camera, so nothing is clamped and no two
// surfaces share z = 1.0. That removes the ties instead of choosing a winner
// for them, which is why the stricter compare op is no longer buying anything.
void SceneRecordingSession::drawFaces(const ScenePass& pass)
{
    const GpuPhase phase(*this, VulkanGpuPhase::SceneFaces, pass.timed && pass.opaque);
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    if (pass.opaque) {
        drawGroundChunks(pass.scene);
    }
    setDrawState({ .depthWrite = pass.opaque });
    QuadRun run(*this);
    for (const std::size_t faceIndex :
         pass.opaque ? scene.opaqueFaceIndices : scene.translucentFaceIndices) {
        const PreparedIsoFace& face = scene.isoFaces[faceIndex];
        if (!pass.draws(face.material == PreparedSurfaceMaterial::MirrorEnergy)) {
            continue;
        }
        const GroundPaint paint = groundPaintOf(frame, face);
        // A face in the opaque list can still carry a sub-1.0 alpha - the
        // editor's ladder-rung preview does - and those must keep the blend
        // unit. Everything else in this pass writes coverage it fully owns.
        const RenderPipeline pipeline = facePipeline(
            face.material, paint.textures != nullptr, pass.opaque && face.color.w >= 1.0f);
        const bool body = face.material == PreparedSurfaceMaterial::GroundBody;
        const uint32_t vertexCount = body ? groundBodyVertexCount : 6;
        if (pipeline != boundPipeline_) {
            // Nothing else can interrupt a run: whatever differs per draw lies
            // in its entry. Bodies have pipelines of their own, so a run never
            // mixes vertex counts.
            run.flush();
            bindPipeline(pipeline);
        }
        ++stats_.visibleFaces;
        countGeometry(vertexCount);
        if (paint.textures) {
            run.add(writeGroundFace(frame, face, paint));
        } else {
            run.add(writeFace(pass.scene, face));
        }
    }
    run.flush();
}

uint32_t SceneRecordingSession::writeFace(const SceneInput& scene, const PreparedIsoFace& face)
{
    const float seconds = scene.frameData.effectAnimationTimeSeconds;
    switch (facePipeline(face.material, false, false)) {
    case RenderPipeline::Water:
        return writeWaterFace(scene, face);
    case RenderPipeline::PortalEnergy:
        return writeDrawInstance(portalFace(face, seconds));
    case RenderPipeline::SongArea:
        return writeDrawInstance(songFace(face, seconds));
    case RenderPipeline::MirrorEnergy:
        return writeDrawInstance(energyFace(face, seconds));
    default:
        return writeDrawInstance(flatFace(scene.frameData, face));
    }
}

// Particles keep the blend order they were prepared in. Runs split only where
// the depth mode changes or draw instances stop being consecutive: textures
// and nine-slice data lie in each instance.
void SceneRecordingSession::drawParticles(const ScenePass& pass)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record particles");
    const GpuPhase phase(*this, VulkanGpuPhase::SceneParticles, pass.timed);
    const std::vector<PreparedParticle>& particles = pass.scene.prepared.particles;
    const auto count = static_cast<uint32_t>(particles.size());
    stats_.visibleFaces += count;
    countGeometry(6, count);
    const uint32_t drawCallsBefore = stats_.drawCalls;
    bindPipeline(RenderPipeline::Scene);
    QuadRun run(*this);
    bool depthTest = true;
    setDrawState({ .depthWrite = false });
    for (const PreparedParticle& particle : particles) {
        if (particle.waitsForTexture && !models_.textureReady(particle.texture)) {
            continue;
        }
        if (depthTest == particle.drawOnTop) {
            run.flush();
            depthTest = !particle.drawOnTop;
            setDrawState({ .depthTest = depthTest, .depthWrite = false });
        }
        run.add(writeParticle(particle));
    }
    run.flush();
    stats_.particleDrawCalls += stats_.drawCalls - drawCallsBefore;
}

// Fire and beams of light own their passData lanes; see FlameStream.glsl and
// BeamStream.glsl. Any other particle is a texture, sliced or whole.
uint32_t SceneRecordingSession::writeParticle(const PreparedParticle& particle)
{
    const std::array<Vec3, 4>& corners = particle.vertices;
    GpuDrawInstance constants {
        .vertices = quadVertices(corners, worldSpaceQuad),
        .passData = {},
        .color = toVec4(xyz(particle.color) * std::max(particle.emissiveStrength, 0.0f),
            particle.color.w),
        .materialOptions = { 0.0f, 1.0f, 1.0f, 0.0f },
        .textureOptions = {
            shaderValue(DrawMaterialMode::ProceduralTexture),
            static_cast<float>(particle.texture.value),
            0.0f,
            particle.flipTextureV ? -1.0f : 1.0f,
        },
    };
    if (particle.beamStream) {
        const RenderFrameData::BeamStream& beam = *particle.beamStream;
        constants.passData = {
            // Where it is along its path, how its ends close, and its width
            // and streaks.
            Vec4 { beam.timeSeconds, beam.pathOffset, beam.pathLength, beam.seed },
            Vec4 { beam.startFade, beam.endFade, beam.startFlare, beam.endFlare },
            Vec4 { particle.beamWidth, beam.flowSpeed, beam.streakStrength, 0.0f },
            Vec4 {},
        };
        constants.textureOptions.x = shaderValue(DrawMaterialMode::BeamStream);
    } else if (particle.flameStream) {
        const RenderFrameData::FlameStream& flame = *particle.flameStream;
        constants.passData = {
            Vec4 { flame.timeSeconds, flame.pathOffset, flame.pathLength, flame.seed },
            particle.flameSurface,
            toVec4(particle.flameAxis, particle.flameCapT.x),
            Vec4 { particle.flameCapT.y, particle.flameImpact.x, particle.flameImpact.y,
                particle.flameImpact.z },
        };
        constants.textureOptions.x = shaderValue(DrawMaterialMode::FlameStream);
    } else if (particle.textureNineSlice.enabled()) {
        const NineSliceDrawData slices = nineSliceDrawData(particle.textureNineSlice,
            { distance(corners[1], corners[0]), distance(corners[3], corners[0]) });
        constants.passData[0] = slices.sourceBorders;
        constants.passData[1] = slices.targetExtentAndSourcePixelScale;
    }
    return writeDrawInstance(constants);
}

} // namespace sokoban
