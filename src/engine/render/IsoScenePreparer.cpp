#include "engine/render/IsoScenePreparer.hpp"

#include "engine/BoardLayout.hpp"
#include "engine/CliffWallGeometry.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/Profiler.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/render/GroundChunkGeometry.hpp"
#include "engine/render/IsoSceneParts.hpp"
#include "engine/render/LightingConfig.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace sokoban {
namespace {

using namespace isoScene;

TileRenderLayout calculateTileLayout(const RenderFrameData& frameData, Vec2 renderExtent)
{
    const BoardPixelLayout pixelLayout = calculateBoardPixelLayout(
        renderExtent, frameData.boardWidth, frameData.boardHeight);
    return {
        .boardBottomLeft = {
            -1.0f + 2.0f * pixelLayout.bottomLeft.x / renderExtent.x,
            1.0f - 2.0f * pixelLayout.bottomLeft.y / renderExtent.y,
        },
        .tileSize = {
            2.0f * pixelLayout.tileSize / renderExtent.x,
            2.0f * pixelLayout.tileSize / renderExtent.y,
        },
    };
}

// Whether a point light of the frame draws shadows this frame.
bool castsPointShadows(const RenderFrameData::PointLight& light)
{
    return light.castsShadows && light.intensity > 0.0f && light.range > config::pointShadowNearPlane;
}

std::span<const RenderFrameData::PointLight> pointLights(const RenderFrameData& frame)
{
    return std::span(frame.lighting.pointLights).first(
        std::min<std::size_t>(frame.lighting.pointLightCount, RenderFrameData::pointLightCapacity));
}

// ----------------------------------------------------------- ground caps

// Whether painted patches stand in for the flat top of a tile. `rim` is its
// surface in the rim cache.
bool hasCapPatches(const RenderFrameData::Tile& tile, const GroundRimSurface* rim)
{
    return (!tile.model.isCube() && (tile.groundModule || tile.cliffWall)) || (rim && rim->count != 0);
}

// Calls `visit(vertices, normal, wallCoverage)` for each of those patches.
template <typename Visit>
void visitCapPatches(const RenderFrameData::Tile& tile, const GroundRimSurface* rim, Visit&& visit)
{
    if (!tile.model.isCube() && tile.groundModule) {
        const auto surface = groundTileTopSurface(tile);
        for (const auto& patch : surface.faces()) visit(patch.vertices, patch.normal, patch.wallCoverage);
    } else if (!tile.model.isCube() && tile.cliffWall) {
        for (const auto& patch : cliffWallTopPatches(tile)) {
            visit(patch, Vec3 { 0.0f, 0.0f, 1.0f }, std::array<float, 4> {});
        }
    } else if (rim) {
        for (const auto& patch : std::span(rim->patches).first(rim->count)) {
            visit(patch.vertices, patch.normal, patch.wallCoverage);
        }
    }
}

// More faces than the frame can need, whatever turns towards the camera.
std::size_t mostFaces(const RenderFrameData& frame, const GroundRimSurfaceCache& rims)
{
    std::size_t count = frame.tiles.size() * 5 + frame.waterSurfaces.size() * 5 + frame.isoFaces.size() +
        rims.surfaceCount() * GroundRimSurface::capacity;
    for (const auto& tile : frame.tiles) {
        // Its top, two visible sides and their undersides.
        if (tile.groundBody) count += 5;
        if (tile.model.isCube()) continue;
        if (tile.groundModule) count += groundTileTopPatchCountFor(tile);
        else if (tile.cliffWall) count += cliffWallTopPatchCount;
    }
    return count;
}

auto groundChunkCellKey(GridPosition3 cell)
{
    return std::tuple { cell.z, cell.y, cell.x };
}

bool validGroundChunkMaterial(
    const RenderFrameData& frameData, const RenderFrameData::Tile& tile)
{
    if (tile.groundSplat) {
        return tile.groundSplat->valid();
    }
    if (const auto* region = frameData.groundSplatRegionAt(tile.cell)) {
        return region->textures.valid();
    }
    return frameData.groundSplat.valid();
}

// Point-shadow caster lists still use the individual cap path. Keep the
// complete prototype on that path whenever a point shadow is active.
bool drawsGroundChunks(const RenderFrameData& frame)
{
    return frame.groundChunksRequested && frame.groundChunksReady && frame.groundChunks &&
        frame.viewMode == RenderViewMode::Isometric3D &&
        std::ranges::none_of(pointLights(frame), castsPointShadows);
}

// Chooses the baked chunks that match this frame's tiles exactly, and marks
// the tiles whose caps they draw.
void prepareGroundChunkDraws(PreparedRenderScene& scene,
    const RenderFrameData& frameData, std::vector<std::size_t>& tileOrder)
{
    scene.groundChunks.reset();
    scene.groundChunkDraws.clear();
    scene.groundChunkTileMask.assign(frameData.tiles.size(), uint8_t { 0 });
    if (!drawsGroundChunks(frameData)) return;

    tileOrder.clear();
    tileOrder.reserve(frameData.tiles.size());
    for (std::size_t index = 0; index < frameData.tiles.size(); ++index) {
        if (isGroundChunkTileEligible(frameData.tiles[index])) tileOrder.push_back(index);
    }
    const auto cellKeyOf = [&](std::size_t index) { return groundChunkCellKey(frameData.tiles[index].cell); };
    std::ranges::sort(tileOrder, {}, cellKeyOf);

    // Takes the tile a chunk expects, unless the frame has none like it, has
    // two in its cell, or another slot has it already.
    const auto claim = [&](const auto& expected) -> std::optional<std::size_t> {
        const auto found = std::ranges::equal_range(
            tileOrder, groundChunkCellKey(expected.cell), {}, cellKeyOf);
        if (found.size() != 1) return std::nullopt;
        const std::size_t index = found.front();
        const auto& tile = frameData.tiles[index];
        if (groundRimSurfaceKey(tile) != expected.key || scene.groundChunkTileMask[index] != 0 ||
            !validGroundChunkMaterial(frameData, tile)) return std::nullopt;
        scene.groundChunkTileMask[index] = 1;
        return index;
    };
    const auto& chunks = frameData.groundChunks->chunks;
    scene.groundChunkDraws.reserve(chunks.size());
    for (std::size_t chunkIndex = 0; chunkIndex < chunks.size(); ++chunkIndex) {
        const GroundChunk& chunk = chunks[chunkIndex];
        PreparedGroundChunkDraw draw { .chunkIndex = chunkIndex };
        if (chunk.tiles.empty() || chunk.tiles.size() > draw.tileIndices.size() ||
            chunk.vertices.empty() || chunk.indices.empty() || chunk.indices.size() % 3 != 0) {
            continue;
        }
        for (const auto& expected : chunk.tiles) {
            const auto index = claim(expected);
            if (!index) break;
            if (frameData.tiles[*index].pickable) draw.pickableTiles |= uint64_t { 1 } << draw.tileCount;
            draw.tileIndices[draw.tileCount++] = *index;
        }
        if (draw.tileCount == chunk.tiles.size()) {
            scene.groundChunkDraws.push_back(draw);
        } else {
            for (uint32_t slot = 0; slot < draw.tileCount; ++slot) {
                scene.groundChunkTileMask[draw.tileIndices[slot]] = 0;
            }
        }
    }
    if (!scene.groundChunkDraws.empty()) scene.groundChunks = frameData.groundChunks;
}

// --------------------------------------------------------- shadow casters

// Where a body's shadow casters stand: behind its deepest recess, so that the
// rock never falls into the shadow of its own cell.
BoxCorners groundBodyShadowCorners(const RenderFrameData::Tile& tile)
{
    BoxCorners result = logicalTileCorners(tile);
    const float inset = tile.groundBodyCliff ? groundBodyCliffShadowInset : groundBodyShadowInset;
    for (std::size_t corner = 0; corner < result.size(); ++corner) {
        const bool west = cornerIsWest(corner);
        const bool north = cornerIsNorth(corner);
        if (tile.groundModuleSideMask & (west ? groundWestSide : groundEastSide)) {
            result[corner].x += west ? inset : -inset;
        }
        if (tile.groundModuleSideMask & (north ? groundNorthSide : groundSouthSide)) {
            result[corner].y += north ? inset : -inset;
        }
    }
    return result;
}

bool drawsModel(const RenderFrameData::Tile& tile)
{
    return !tile.model.isCube() &&
        (!tile.groundModule || tile.groundModuleSideMask != 0 || tile.groundModuleBottom);
}

void prepareShadowCasters(const RenderFrameData& frameData, std::span<const BoxCorners> tileCorners,
    const GroundRimSurfaceCache& rims, PreparedRenderScene& scene)
{
    const auto appendFace = [&](const std::array<Vec3, 4>& vertices) {
        scene.shadowFaces.push_back(vertices);
        scene.shadowFaceBounds.push_back(aabbFromPoints(vertices));
    };
    for (std::size_t tileIndex = 0; tileIndex < frameData.tiles.size(); ++tileIndex) {
        const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
        if (tile.isEditorPreview || tile.isResizePreview || tile.pickOnly || isEnergyEffect(tile.effect)) {
            continue;
        }
        if (drawsModel(tile)) scene.shadowModelIndices.push_back(tileIndex);
        if (!tile.model.isCube()) {
            // Rock assets contain the sides; the painted top belongs to the
            // tile renderer and must also close the body's shadow volume.
            if ((!tile.groundTop && tile.effect != RenderSurfaceEffect::GroundSplat) ||
                scene.groundChunkTileMask[tileIndex] != 0) continue;
            const GroundRimSurface* rim = rims.surfaceForTileIndex(tileIndex);
            if (hasCapPatches(tile, rim)) {
                visitCapPatches(tile, rim, [&](const auto& vertices, Vec3, const auto&) { appendFace(vertices); });
            } else {
                appendFace(boxTop(tileCorners[tileIndex]));
            }
            continue;
        }
        const BoxCorners corners = tile.groundBody ? groundBodyShadowCorners(tile) : tileCorners[tileIndex];
        if (std::max(tile.height, 0.0f) <= 0.0f) {
            appendFace(boxBottom(corners));
            continue;
        }
        for (const BoxSide& side : boxSides) appendFace(side.of(corners));
        appendFace(boxTop(corners));
    }
    for (const RenderFrameData::IsoFace& face : frameData.isoFaces) {
        if (face.castsShadows && !face.isResizePreview && !isEnergyEffect(face.effect)) {
            appendFace(face.vertices);
        }
    }
}

void preparePointShadowCasters(
    const RenderFrameData& frameData, bool rangeCulling, PreparedRenderScene& scene)
{
    const auto lights = pointLights(frameData);
    for (std::size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex) {
        const RenderFrameData::PointLight& light = lights[lightIndex];
        if (!castsPointShadows(light)) continue;
        PreparedPointShadowCasters& casters = scene.pointShadowCasters[lightIndex];
        casters.faceIndices.reserve(scene.shadowFaces.size());
        casters.modelTileIndices.reserve(scene.shadowModelIndices.size());
        const Sphere influence { light.position, light.range };
        for (std::size_t faceIndex = 0; faceIndex < scene.shadowFaceBounds.size(); ++faceIndex) {
            if (!rangeCulling || intersects(scene.shadowFaceBounds[faceIndex], influence)) {
                casters.faceIndices.push_back(faceIndex);
            }
        }
        // Non-cube model bounds remain provisional until the loaded mesh AABB
        // joins the retained-renderable contract. Fail open rather than clip a
        // caster whose authored mesh extends outside its logical unit box.
        for (std::size_t tileIndex : scene.shadowModelIndices) {
            if (!light.excludesShadowCaster(tileIndex)) casters.modelTileIndices.push_back(tileIndex);
        }
        const auto candidates = static_cast<uint32_t>(scene.shadowFaces.size());
        const auto inRange = static_cast<uint32_t>(casters.faceIndices.size());
        scene.pointShadowFaceCandidates += candidates;
        scene.pointShadowFacesInRange += inRange;
        scene.pointShadowFacesCulled += candidates - inRange;
    }
}

// ----------------------------------------------------------- drawn faces

// Adds a face to the scene, and to the list it is drawn from if it is.
void placeFace(PreparedRenderScene& scene, const PreparedIsoFace& source, bool drawn, bool translucent)
{
    if (drawn) {
        (translucent ? scene.translucentFaceIndices : scene.opaqueFaceIndices).push_back(scene.isoFaces.size());
    }
    if (source.pickable) scene.pickFaceIndices.push_back(scene.isoFaces.size());
    float depth = 0.0f;
    for (const Vec3 vertex : source.worldVertices) depth += cameraDepth(scene.isoLayout, vertex);
    scene.isoFaces.push_back(source);
    scene.isoFaces.back().depth = depth * 0.25f;
}

// The same for a face of a solid, which is left out when it faces away.
void placeSolidFace(PreparedRenderScene& scene, const PreparedIsoFace& source, bool drawn)
{
    if (!faceVisible(scene.isoLayout, source.worldVertices, source.normal)) return;
    placeFace(scene, source, drawn, source.blurBehind ||
        source.material == PreparedSurfaceMaterial::ResizePreview ||
        source.material == PreparedSurfaceMaterial::Water || isEnergyMaterial(source.material));
}

// A displaced ground or cliff body: its top, the sides that stand open and the
// fringes of rock below them.
void appendGroundBodyFaces(PreparedRenderScene& scene, const RenderFrameData::Tile& tile,
    const PreparedIsoFace& topFace, bool visible)
{
    const auto append = [&](const std::array<Vec3, 4>& vertices, Vec3 normal, GroundBodyFace side, bool fringe) {
        PreparedIsoFace face = topFace;
        face.worldVertices = vertices;
        face.normal = normal;
        face.pickable = false;
        face.material = PreparedSurfaceMaterial::GroundBody;
        face.groundBodyFlags = packGroundBodyFlags(tile.groundBodyNeighbors, side,
            tile.groundBodyCapped, tile.groundBodyCliff, fringe, tile.groundSplat->body,
            fringe && (tile.groundBodyAbutted & (1U << (static_cast<uint32_t>(side) - 1U))) != 0,
            tile.groundBodyMet, tile.groundBodyBlendBelow);
        face.groundBodyBase = tile.baseElevation;
        placeSolidFace(scene, face, visible);
    };
    const BoxCorners box = logicalTileCorners(tile);
    // Nothing displaces a top that is walled in all round: it stays the box's.
    if (tile.groundBodyNeighbors != 0xff) {
        append(boxTop(box), { 0.0f, 0.0f, 1.0f }, GroundBodyFace::Top, false);
    }
    BoxCorners below = box;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        below[corner].z -= groundBodyFringeDepth;
        below[corner + 4] = box[corner];
    }
    for (std::size_t index = 0; index < boxSides.size(); ++index) {
        if (tile.groundBodyNeighbors & (1U << index)) continue;
        const BoxSide& side = boxSides[index];
        const auto face = static_cast<GroundBodyFace>(index + 1);
        append(side.of(box), side.normal, face, false);
        // Over rock on a lower layer only the parts behind a lower block stay,
        // which close the gap between the two and hang where nobody sees them.
        if (tile.groundModuleBottom && (!tile.groundAboveLowest || (tile.groundBodyAbutted & (1U << index)))) {
            append(side.of(below), side.normal, face, true);
        }
    }
}

// Tile faces: the five faces of every tile in the frame, each with the
// material, pick bounds and grid overlay that tile asks for.
void appendTileFaces(PreparedRenderScene& scene, const RenderFrameData& frameData,
    std::span<const BoxCorners> tileCorners, const GroundRimSurfaceCache& rims)
{
    constexpr Vec3 up { 0.0f, 0.0f, 1.0f };
    for (std::size_t tileIndex = 0; tileIndex < frameData.tiles.size(); ++tileIndex) {
        const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
        const bool visible = scene.renderables[tileIndex].mainSceneVisible;
        const bool painted = tile.effect == RenderSurfaceEffect::GroundSplat && !tile.pickOnly;
        const bool drawCube = tile.model.isCube() && !tile.pickOnly && !tile.groundBody;
        // The top is drawn here unless a chunk has it, or patches of the
        // tile's own stand in for it.
        const bool chunked = scene.groundChunkTileMask[tileIndex] != 0;
        const bool drawTop = visible && !chunked && (drawCube || painted || (tile.groundTop && !tile.pickOnly));

        // What every face of this tile carries. Visual scaling can move an
        // edge tile's origin into the neighboring cell. Bounds checks belong
        // to its authored cell, even when its rendered geometry extends
        // beyond the board.
        const PreparedIsoFace side {
            .color = tile.color,
            .cell = tile.cell,
            .pickBoundsCell = xy(tile.cell),
            .blurBehind = tile.blurBehind,
            .showGrid = tile.showGrid,
            .isEditorPreview = tile.isEditorPreview,
            .pickable = tile.pickable && !tile.isEditorPreview && !tile.isResizePreview &&
                !isEnergyEffect(tile.effect),
            .material = tile.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
                                             : energyMaterialOrStandard(tile.effect),
        };
        // Splatting is a top-surface treatment; rocky sides use their own
        // glTF geometry and materials without affecting the painted surface.
        PreparedIsoFace top = side;
        top.rockScratchGround = tile.groundTop && !tile.cliffWall && !tile.groundBodyCliff;
        top.gridSize = tile.size;
        top.groundSplat = tile.groundSplat;
        top.groundSplatOrigin = tile.groundSplatOrigin;
        if (painted && !tile.isResizePreview) top.material = PreparedSurfaceMaterial::GroundSplat;

        // The faces of the tile's logical box. Only these extend picking past
        // the board and mark a portal aperture.
        const auto placeBoxFace = [&](PreparedIsoFace face, const std::array<Vec3, 4>& vertices, Vec3 normal,
                                      Vec2 gridSize, bool drawn) {
            face.worldVertices = vertices;
            face.normal = normal;
            face.gridSize = gridSize;
            face.pickOutsideBoard = tile.pickOutsideBoard;
            face.portalAperture = tile.portalAperture;
            placeSolidFace(scene, face, drawn);
        };
        // Authored model transforms describe how mesh-local coordinates
        // reach the world, but their unit cube is not necessarily the
        // model's logical editor hit box. Model-backed editor objects such
        // as selector flags carry an explicit centered position/size/
        // height for picking, so use that volume for their invisible
        // faces while leaving their visual transform untouched.
        const BoxCorners corners = drawCube && !tile.pickHeight
            ? tileCorners[tileIndex] : logicalTileCorners(tile, tile.pickHeight);
        const float height = std::max(tile.pickHeight.value_or(tile.height), 0.0f);
        if (height > 0.0f) {
            for (std::size_t index = 0; index < boxSides.size(); ++index) {
                placeBoxFace(side, boxSides[index].of(corners), boxSides[index].normal,
                    { index % 2 == 0 ? tile.size.x : tile.size.y, height }, drawCube && visible);
            }
        }
        // Keep the logical box for tile selection, but paint picking
        // must hit the actual sloped surface rather than this plane.
        const GroundRimSurface* rim = rims.surfaceForTileIndex(tileIndex);
        const bool capped = hasCapPatches(tile, rim);
        PreparedIsoFace flatTop = top;
        if (capped || chunked) flatTop.material = PreparedSurfaceMaterial::Standard;
        placeBoxFace(flatTop, height > 0.0f ? boxTop(corners) : boxBottom(corners), up, tile.size,
            drawTop && !capped && (!tile.groundBody || tile.groundBodyNeighbors == 0xff));
        if (capped && !chunked && !tile.pickOnly) {
            visitCapPatches(tile, rim,
                [&](const std::array<Vec3, 4>& vertices, Vec3 normal, const std::array<float, 4>& wallCoverage) {
                    PreparedIsoFace patch = top;
                    patch.worldVertices = vertices;
                    patch.normal = normal;
                    patch.groundRimSurface = true;
                    patch.groundRimWallCoverage = wallCoverage;
                    placeSolidFace(scene, patch, drawTop);
                });
        }
        if (tile.groundBody && !tile.pickOnly) appendGroundBodyFaces(scene, tile, top, visible);

        if (visible && !tile.pickOnly && drawsModel(tile)) {
            (tile.isResizePreview || tile.blurBehind || tile.color.w < 1.0f || isEnergyEffect(tile.effect)
                    ? scene.translucentModelIndices
                    : scene.opaqueModelIndices)
                .push_back(tileIndex);
        }
    }
}

// Authored isometric faces: drawn whichever way they face, and visible on the
// same terms as the renderable that carries them.
void appendSourceIsoFaces(PreparedRenderScene& scene, const RenderFrameData& frameData)
{
    for (std::size_t index = 0; index < frameData.isoFaces.size(); ++index) {
        const RenderFrameData::IsoFace& source = frameData.isoFaces[index];
        const PreparedIsoFace face {
            .worldVertices = source.vertices,
            .normal = normalize(cross(
                source.vertices[1] - source.vertices[0], source.vertices[2] - source.vertices[0])),
            .color = source.color,
            .gridSize = source.songPath,
            .material = source.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
                                               : energyMaterialOrStandard(source.effect),
        };
        placeFace(scene, face, scene.renderables[frameData.tiles.size() + index].mainSceneVisible,
            source.translucent || source.isResizePreview || isEnergyMaterial(face.material));
    }
}

// The rectangle a water surface covers. The exterior strips are deliberately
// excluded from camera fit, but still need to reach every visible ray/plane
// intersection. Extending only these large, non-pickable strips preserves the
// authored shoreline cells while avoiding a far-edge seam at wide aspect
// ratios or low camera pitches.
FramedBoardArea waterArea(const PreparedRenderScene& scene,
    const RenderFrameData& frameData, const RenderFrameData::WaterSurface& water)
{
    FramedBoardArea area { water.position, water.position + water.size };
    if (water.pickable || water.isResizePreview || (water.size.x <= 1.0f && water.size.y <= 1.0f)) {
        return area;
    }
    PlaneHits seen = visiblePlaneHits(scene.isoLayout, scene.renderExtent, water.elevation);
    if (seen.count == 0) return area;
    constexpr Vec2 padding { 0.5f, 0.5f };
    seen.area.minimum = seen.area.minimum - padding;
    seen.area.maximum = seen.area.maximum + padding;

    const bool west = area.maximum.x <= -1.0f;
    const bool east = !west && area.minimum.x >= static_cast<float>(frameData.boardWidth) + 1.0f;
    const bool north = area.maximum.y <= -1.0f;
    const bool south = !north && area.minimum.y >= static_cast<float>(frameData.boardHeight) + 1.0f;
    if (west) area.minimum.x = std::min(area.minimum.x, seen.area.minimum.x);
    if (east) area.maximum.x = std::max(area.maximum.x, seen.area.maximum.x);
    // The left/right continuations own the exterior corners and already reach
    // the full visible Y range. Extending the other two in X would shade those
    // corners twice.
    if (west || east || north) area.minimum.y = std::min(area.minimum.y, seen.area.minimum.y);
    if (west || east || south) area.maximum.y = std::max(area.maximum.y, seen.area.maximum.y);
    return area;
}

// The order the recorder draws the finished face lists in. Runs last, once
// every face is in.
void orderIsoFaces(PreparedRenderScene& scene, bool opaqueFrontToBackSort)
{
    auto fartherFirst = [&](std::size_t left, std::size_t right) {
        return scene.isoFaces[left].depth > scene.isoFaces[right].depth;
    };
    auto nearerFirst = [&](std::size_t left, std::size_t right) {
        return scene.isoFaces[left].depth < scene.isoFaces[right].depth;
    };
    // Opaque geometry draws nearest first so the depth test rejects
    // occluded fragments before they are shaded. Back-to-front is the
    // painter's-algorithm order, which guarantees the opposite: every
    // hidden surface is shaded and then overwritten. Picking is unaffected
    // - it walks pickFaceIndices, which is unsorted and compares depth
    // explicitly.
    //
    // Two things make the opaque order matter anyway, and front-to-back
    // has to handle both or it silently breaks geometry that the
    // painter's order was covering for:
    //
    // 1. A face in this list may carry a sub-1.0 alpha - the editor's
    //    ladder-rung preview does. Those blend, and they write depth.
    //    Drawn front to back, such a face writes depth before the
    //    geometry behind it is drawn, so it blends against the
    //    background instead of against that geometry, and the result is
    //    a hole rather than a tint. They are partitioned off and drawn
    //    last, farthest first, which is the order the whole list used to
    //    be in.
    // 2. Coincident fully opaque surfaces are resolved by the depth
    //    test, and LESS_OR_EQUAL hands the pixel to whichever drew last.
    //    Reversing the order therefore reverses every tie. The recorder
    //    answers that by running this prefix on LESS; the partition is
    //    what tells it where the prefix ends.
    if (opaqueFrontToBackSort) {
        const auto blendedBegin = std::stable_partition(
            scene.opaqueFaceIndices.begin(), scene.opaqueFaceIndices.end(),
            [&scene](std::size_t index) { return scene.isoFaces[index].color.w >= 1.0f; });
        std::sort(scene.opaqueFaceIndices.begin(), blendedBegin, nearerFirst);
        std::sort(blendedBegin, scene.opaqueFaceIndices.end(), fartherFirst);
        scene.opaqueBlendedFirst = static_cast<std::size_t>(
            blendedBegin - scene.opaqueFaceIndices.begin());
    } else {
        // Legacy order: one back-to-front list, blended faces left
        // interleaved, and no LESS prefix for the recorder to apply.
        std::ranges::sort(scene.opaqueFaceIndices, fartherFirst);
        scene.opaqueBlendedFirst = scene.opaqueFaceIndices.size();
    }
    // A bard's song goes over the water, which would hide the part of the large
    // carpet that it is nearer to the camera than.
    // Composite the portal opening over its diffuse energy. Otherwise the
    // axial sheets paint their intersections across the nearly black core.
    // Keep ordinary translucency, and openings amongst themselves, in depth
    // order. Opaque-world depth testing still occludes every effect.
    const auto blendedLayer = [](PreparedSurfaceMaterial material) {
        switch (material) {
        case PreparedSurfaceMaterial::SongCarpet:
        case PreparedSurfaceMaterial::SongSheet:
        case PreparedSurfaceMaterial::SongVeil:
            return 1;
        case PreparedSurfaceMaterial::PortalEnergy:
            return 2;
        default:
            return 0;
        }
    };
    std::ranges::sort(scene.translucentFaceIndices,
        [&](std::size_t left, std::size_t right) {
            const int leftLayer = blendedLayer(scene.isoFaces[left].material);
            const int rightLayer = blendedLayer(scene.isoFaces[right].material);
            if (leftLayer != rightLayer) return leftLayer < rightLayer;
            return fartherFirst(left, right);
        });
}

} // namespace

bool IsoScenePreparer::addRenderable(PreparedRenderScene& scene, const Frustum* culledTo,
    PreparedRenderable::Kind kind, std::size_t sourceIndex, const RenderableSource& source,
    std::span<const Vec3> points) const
{
    std::vector<CachedRenderable>& cache = renderableCaches_[static_cast<std::size_t>(kind)];
    if (cache.size() <= sourceIndex) cache.resize(sourceIndex + 1);
    CachedRenderable& cached = cache[sourceIndex];
    const bool sameSource = cached.identity != 0 && cached.source == source;
    const bool samePoints = sameSource &&
        std::ranges::equal(points, std::span(cached.points).first(cached.pointCount));
    if (!sameSource) {
        cached.identity = nextRenderableIdentity_++;
        cached.boundsRevision = 1;
        cached.source = source;
    } else if (!samePoints) {
        ++cached.boundsRevision;
    }
    if (!samePoints) {
        cached.pointCount = points.size();
        std::ranges::copy(points, cached.points.begin());
        cached.worldBounds = aabbFromPoints(points);
    }

    // An invalid or provisional bound must fail open. Non-cube model
    // records currently retain their authored unit transform rather than
    // the loaded mesh's local AABB, so they also remain visible until the
    // mesh bound becomes part of the persistent contract.
    const bool visible = !culledTo || !source.model.isCube() || !cached.worldBounds.valid() ||
        intersects(*culledTo, cached.worldBounds);
    scene.renderables.push_back({
        .kind = kind,
        .sourceIndex = sourceIndex,
        .identity = cached.identity,
        .boundsRevision = cached.boundsRevision,
        .worldBounds = cached.worldBounds,
        .boundsReused = samePoints,
        .mainSceneVisible = visible,
    });
    ++(samePoints ? scene.reusedRenderableBounds : scene.rebuiltRenderableBounds);
    ++(visible ? scene.visibleRenderables : scene.culledRenderables);
    return visible;
}

// Water tops and their exposed sides share one set of culling bounds.
void IsoScenePreparer::appendWaterFaces(
    PreparedRenderScene& scene, const RenderFrameData& frameData, const Frustum* culledTo) const
{
    for (std::size_t waterIndex = 0; waterIndex < frameData.waterSurfaces.size(); ++waterIndex) {
        const RenderFrameData::WaterSurface& water = frameData.waterSurfaces[waterIndex];
        const FramedBoardArea area = waterArea(scene, frameData, water);
        const auto corner = [&](Vec2 at, float z) { return Vec3 { at.x, at.y, z }; };
        const float base = water.exposedSides ? water.sideBaseElevation : water.elevation;
        const std::array<Vec3, 2> bounds { corner(area.minimum, base), corner(area.maximum, water.elevation) };
        const bool visible = addRenderable(scene, culledTo, PreparedRenderable::Kind::WaterSurface, waterIndex,
            { .cell = water.cell, .tag = water.shorelineMask }, bounds);

        const PreparedIsoFace surface {
            .color = water.color,
            .cell = water.cell,
            .isEditorPreview = water.isEditorPreview,
            .material = water.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
                                              : PreparedSurfaceMaterial::Water,
        };
        PreparedIsoFace top = surface;
        top.worldVertices = {
            corner(area.minimum, water.elevation),
            corner({ area.maximum.x, area.minimum.y }, water.elevation),
            corner(area.maximum, water.elevation),
            corner({ area.minimum.x, area.maximum.y }, water.elevation),
        };
        top.normal = { 0.0f, 0.0f, 1.0f };
        top.pickBoundsCell = {
            static_cast<int>(std::floor(area.minimum.x + 0.0001f)),
            static_cast<int>(std::floor(area.minimum.y + 0.0001f)),
        };
        top.pickable = water.pickable && !water.isEditorPreview && !water.isResizePreview;
        top.gridSize = area.maximum - area.minimum;
        top.waterOffshore = water.offshore;
        top.shorelineMask = water.shorelineMask;
        top.streamDirection = water.streamDirection;
        top.streamBoundaryMask = water.streamBoundaryMask;
        placeSolidFace(scene, top, visible);
        for (std::size_t index = 0; index < boxSides.size(); ++index) {
            if ((water.exposedSides & (1U << index)) == 0) continue;
            PreparedIsoFace side = surface;
            const Vec3 a = top.worldVertices[boxSides[index].first];
            const Vec3 b = top.worldVertices[boxSides[index].second];
            side.worldVertices = { Vec3 { a.x, a.y, water.sideBaseElevation },
                Vec3 { b.x, b.y, water.sideBaseElevation }, b, a };
            side.normal = boxSides[index].normal;
            side.gridSize = { index % 2 == 0 ? water.size.x : water.size.y,
                water.elevation - water.sideBaseElevation };
            placeSolidFace(scene, side, visible);
        }
    }
}

void IsoScenePreparer::prepare(
    const RenderFrameData& frameData,
    Vec2 renderExtent,
    PreparedRenderScene& scene,
    TaskSystem* auxiliaryTasks) const
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Prepare scene");
    const bool isometric = frameData.viewMode == RenderViewMode::Isometric3D;
    tileCorners_.resize(frameData.tiles.size());
    std::ranges::transform(frameData.tiles, tileCorners_.begin(), isoTileCorners);
    scene.renderExtent = { std::max(renderExtent.x, 1.0f), std::max(renderExtent.y, 1.0f) };
    scene.tileLayout = calculateTileLayout(frameData, scene.renderExtent);
    scene.isoLayout = isoLayoutFor(frameData, scene.renderExtent, tileCorners_);
    scene.shadowLayout = shadowLayoutFor(frameData, tileCorners_);

    // Resolve all owning geometry before workers read it. Paint/material and
    // projection state still comes from this frame, never from the cache.
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Update ground rim surfaces");
        groundRimSurfaceCache_.update(frameData.tiles, frameData.processedGroundArtifact.get());
    }
    scene.reusedGroundRimSurfaces = static_cast<uint32_t>(groundRimSurfaceCache_.reusedSurfaceCount());
    scene.generatedGroundRimSurfaces = static_cast<uint32_t>(groundRimSurfaceCache_.generatedSurfaceCount());
    scene.groundRimSurfaceCacheHits = groundRimSurfaceCache_.hitCount();
    scene.groundRimSurfaceCacheRebuilds = groundRimSurfaceCache_.rebuildCount();
    scene.groundRimSurfaceCacheBytes = groundRimSurfaceCache_.capacityBytes();
    scene.bakedGroundRimSurfaces = static_cast<uint32_t>(groundRimSurfaceCache_.bakedSurfaceCount());
    scene.importedGroundRimSurfaces = static_cast<uint32_t>(groundRimSurfaceCache_.importedSurfaceCount());
    scene.groundRimArtifactImports = groundRimSurfaceCache_.bakedImportCount();
    prepareGroundChunkDraws(scene, frameData, groundChunkTileOrder_);

    const std::size_t faceReserve = mostFaces(frameData, groundRimSurfaceCache_);
    const auto restart = [](auto& list, std::size_t reserve) {
        list.clear();
        list.reserve(reserve);
    };
    restart(scene.isoFaces, faceReserve);
    restart(scene.opaqueFaceIndices, faceReserve);
    restart(scene.translucentFaceIndices, faceReserve);
    restart(scene.pickFaceIndices, faceReserve);
    restart(scene.opaqueModelIndices, 0);
    restart(scene.translucentModelIndices, 0);
    restart(scene.renderables,
        frameData.tiles.size() + frameData.waterSurfaces.size() + frameData.isoFaces.size());
    scene.opaqueBlendedFirst = 0;
    scene.frustumCullingEnabled = frustumCulling_;
    scene.reusedRenderableBounds = 0;
    scene.rebuiltRenderableBounds = 0;
    scene.visibleRenderables = 0;
    scene.culledRenderables = 0;

    // Particles and shadow casters, which only this fills while the lists
    // above are filled below.
    const auto prepareAuxiliary = [&] {
        restart(scene.shadowFaces, faceReserve);
        restart(scene.shadowFaceBounds, faceReserve);
        restart(scene.shadowModelIndices, frameData.tiles.size());
        for (PreparedPointShadowCasters& casters : scene.pointShadowCasters) {
            casters.faceIndices.clear();
            casters.modelTileIndices.clear();
        }
        scene.pointShadowFaceCandidates = 0;
        scene.pointShadowFacesInRange = 0;
        scene.pointShadowFacesCulled = 0;
        prepareParticles(frameData, scene.isoLayout, scene.particles);
        prepareShadowCasters(frameData, tileCorners_, groundRimSurfaceCache_, scene);
        preparePointShadowCasters(frameData, pointShadowRangeCulling_, scene);
    };
    std::optional<TaskSystem::ScopedTask<decltype(prepareAuxiliary)>> auxiliaryTask;
    if (auxiliaryTasks) {
        auxiliaryTask.emplace(*auxiliaryTasks, prepareAuxiliary);
    } else {
        prepareAuxiliary();
    }

    const Frustum mainSceneFrustum = frustumFromViewProjection(
        isoClipFromWorld(scene.isoLayout, scene.renderExtent));
    const Frustum* const culledTo = frustumCulling_ && isometric ? &mainSceneFrustum : nullptr;
    const auto cache = [&](PreparedRenderable::Kind kind, std::size_t count) {
        renderableCaches_[static_cast<std::size_t>(kind)].resize(count);
    };
    cache(PreparedRenderable::Kind::Tile, frameData.tiles.size());
    cache(PreparedRenderable::Kind::IsoFace, frameData.isoFaces.size());
    cache(PreparedRenderable::Kind::WaterSurface, frameData.waterSurfaces.size());
    for (std::size_t index = 0; index < frameData.tiles.size(); ++index) {
        const RenderFrameData::Tile& tile = frameData.tiles[index];
        addRenderable(scene, culledTo, PreparedRenderable::Kind::Tile, index,
            {
                .cell = tile.renderableId == 0 ? tile.cell : GridPosition3 {},
                .model = tile.model,
                .id = tile.renderableId,
                .tag = static_cast<uint32_t>(tile.effect),
            },
            tileCorners_[index]);
    }
    for (std::size_t index = 0; index < frameData.isoFaces.size(); ++index) {
        const RenderFrameData::IsoFace& face = frameData.isoFaces[index];
        addRenderable(scene, culledTo, PreparedRenderable::Kind::IsoFace, index,
            { .tag = static_cast<uint32_t>(face.effect) }, face.vertices);
    }

    for (auto& draw : scene.groundChunkDraws) {
        // Unlike the provisional rock-model bounds, these bounds enclose the
        // actual immutable cap vertices. Keep every participating chunk for
        // shadows and picking; only its main-scene draw is culled.
        const Aabb bounds = scene.groundChunks->chunks[draw.chunkIndex].bounds;
        const auto finite = [](Vec3 point) {
            return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
        };
        draw.mainSceneVisible = !frustumCulling_ || !bounds.valid() || !finite(bounds.minimum) ||
            !finite(bounds.maximum) || intersects(mainSceneFrustum, bounds);
    }

    if (isometric) {
        appendTileFaces(scene, frameData, tileCorners_, groundRimSurfaceCache_);
        appendWaterFaces(scene, frameData, culledTo);
        appendSourceIsoFaces(scene, frameData);
        orderIsoFaces(scene, opaqueFrontToBackSort_);
    }
    if (auxiliaryTask) {
        auxiliaryTask->finish();
    }
    scene.hasTranslucentContent =
        !scene.translucentFaceIndices.empty() ||
        !scene.translucentModelIndices.empty() ||
        !scene.particles.empty() ||
        !frameData.debugItemOutlines.empty() || !frameData.debugItemLinks.empty() ||
        (frameData.occludedPieces != RenderFrameData::OccludedPieces::Hidden && isometric);
}

} // namespace sokoban
