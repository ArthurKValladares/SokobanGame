#include "engine/render/IsoSceneParts.hpp"

#include "engine/render/GroundChunkGeometry.hpp"

#include <cmath>
#include <limits>

// What a prepared scene has under a pixel. Faces are projected here, when a
// pick asks for it, and not while the scene is prepared: most frames of play
// pick nothing.
namespace sokoban {
namespace {

using isoScene::faceVisible;

// Screen-space barycentric weights of `point` within a triangle, or nothing
// when the point is outside it or the triangle is degenerate.
std::optional<Vec3> triangleWeights(Vec2 point, Vec2 a, Vec2 b, Vec2 c)
{
    constexpr float epsilon = 0.00001f;
    const float area = cross2D(b - a, c - a);
    if (std::abs(area) <= epsilon) {
        return std::nullopt;
    }
    const float weightA = cross2D(b - point, c - point) / area;
    const float weightB = cross2D(c - point, a - point) / area;
    const float weightC = 1.0f - weightA - weightB;
    if (weightA < -epsilon || weightB < -epsilon || weightC < -epsilon) {
        return std::nullopt;
    }
    return Vec3 { weightA, weightB, weightC };
}

// A face as it is drawn into a target, and the point of it under a pixel.
class PixelFace {
public:
    PixelFace(const PreparedRenderScene& scene, const PreparedIsoFace& face, Vec2 outputExtent)
        : world_(face.worldVertices)
        , projected_(IsoScenePreparer::projectFace(scene, face.worldVertices))
    {
        for (std::size_t corner = 0; corner < pixels_.size(); ++corner) {
            pixels_[corner] = clipToPixels(projected_.corners[corner], outputExtent);
        }
    }

    struct Hit {
        std::array<std::size_t, 3> triangle;
        Vec3 weights;
        float depth;
    };
    [[nodiscard]] std::optional<Hit> hit(Vec2 pixel) const
    {
        using Triangle = std::array<std::size_t, 3>;
        for (const Triangle& triangle : { Triangle { 0, 1, 2 }, Triangle { 0, 2, 3 } }) {
            const auto [a, b, c] = triangle;
            if (const auto weights = triangleWeights(pixel, pixels_[a], pixels_[b], pixels_[c])) {
                return Hit { triangle, *weights,
                    weights->x * projected_.corners[a].z + weights->y * projected_.corners[b].z +
                        weights->z * projected_.corners[c].z };
            }
        }
        return std::nullopt;
    }

    // Interpolate the actual surface, including sloped rim patches. Correcting
    // screen weights by clip W makes this agree with the GPU's world position.
    [[nodiscard]] std::optional<Vec3> worldPoint(const Hit& hit) const
    {
        const std::array<float, 3> screenWeights { hit.weights.x, hit.weights.y, hit.weights.z };
        float total = 0.0f;
        Vec3 accumulated {};
        for (std::size_t i = 0; i < hit.triangle.size(); ++i) {
            const std::size_t corner = hit.triangle[i];
            const float weight = screenWeights[i] / projected_.clipW[corner];
            total += weight;
            accumulated += world_[corner] * weight;
        }
        if (std::abs(total) <= 0.00001f) return std::nullopt;
        return accumulated / total;
    }

private:
    const std::array<Vec3, 4>& world_;
    IsoScenePreparer::ProjectedFace projected_;
    std::array<Vec2, 4> pixels_ {};
};

// The caps drawn as whole chunks, a triangle at a time. The prepared scene
// owns their geometry and picking flags.
template <typename Visit>
void visitGroundChunkPickFaces(const PreparedRenderScene& scene, Visit&& visit)
{
    if (!scene.groundChunks) return;
    for (const auto& draw : scene.groundChunkDraws) {
        if (draw.chunkIndex >= scene.groundChunks->chunks.size()) continue;
        const GroundChunk& chunk = scene.groundChunks->chunks[draw.chunkIndex];
        for (std::size_t first = 0; first + 2 < chunk.indices.size(); first += 3) {
            const uint32_t a = chunk.indices[first];
            const uint32_t b = chunk.indices[first + 1];
            const uint32_t c = chunk.indices[first + 2];
            if (a >= chunk.vertices.size() || b >= chunk.vertices.size() ||
                c >= chunk.vertices.size()) continue;
            const GroundChunkVertex& va = chunk.vertices[a];
            const GroundChunkVertex& vb = chunk.vertices[b];
            const GroundChunkVertex& vc = chunk.vertices[c];
            if (va.tileSlot >= draw.tileCount || va.tileSlot >= chunk.tiles.size() ||
                va.tileSlot != vb.tileSlot || va.tileSlot != vc.tileSlot) continue;
            const std::array<Vec3, 4> world { va.position, vb.position, vc.position, vc.position };
            if (!faceVisible(scene.isoLayout, world, va.normal)) continue;
            const GridPosition3 cell = chunk.tiles[va.tileSlot].cell;
            visit(PreparedIsoFace {
                .worldVertices = world,
                .normal = va.normal,
                .cell = cell,
                .pickBoundsCell = xy(cell),
                .pickable = (draw.pickableTiles & (uint64_t { 1 } << va.tileSlot)) != 0,
                .groundRimSurface = true,
                .material = PreparedSurfaceMaterial::GroundSplat,
            });
        }
    }
}

struct GridFaceHit {
    GridPosition3 cell;
    bool portalAperture;
};

std::optional<GridFaceHit> pickNearestGridFace(
    const PreparedRenderScene& scene,
    Vec2 pixelPosition,
    Vec2 outputExtent,
    uint32_t boardWidth,
    uint32_t boardHeight,
    uint32_t gridPickBorder,
    bool allowNeighboringPortals)
{
    if (outputExtent.x <= 0.0f || outputExtent.y <= 0.0f) {
        return std::nullopt;
    }

    std::optional<GridFaceHit> picked;
    float pickedDepth = std::numeric_limits<float>::max();
    const int border = static_cast<int>(gridPickBorder);
    const auto considerFace = [&](const PreparedIsoFace& face) {
        if (!face.pickable) return;
        const bool onBoard = inRectangle(face.pickBoundsCell, { -border, -border },
            boardWidth + 2 * gridPickBorder, boardHeight + 2 * gridPickBorder);
        if (!onBoard && !face.pickOutsideBoard && !(allowNeighboringPortals && face.portalAperture)) return;
        const auto hit = PixelFace(scene, face, outputExtent).hit(pixelPosition);
        if (!hit || hit->depth >= pickedDepth) return;
        picked = GridFaceHit { face.cell, face.portalAperture };
        pickedDepth = hit->depth;
    };
    for (std::size_t faceIndex : scene.pickFaceIndices) {
        considerFace(scene.isoFaces[faceIndex]);
    }
    visitGroundChunkPickFaces(scene, considerFace);
    return picked;
}

} // namespace

std::optional<GridPosition3> IsoScenePreparer::pickGridCell(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent,
    uint32_t boardWidth, uint32_t boardHeight, uint32_t gridPickBorder)
{
    const auto hit = pickNearestGridFace(
        scene, pixelPosition, outputExtent, boardWidth, boardHeight, gridPickBorder, false);
    return hit ? std::optional { hit->cell } : std::nullopt;
}

std::optional<GridPosition3> IsoScenePreparer::pickPortalCell(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent,
    uint32_t boardWidth, uint32_t boardHeight, uint32_t gridPickBorder)
{
    const auto hit = pickNearestGridFace(
        scene, pixelPosition, outputExtent, boardWidth, boardHeight, gridPickBorder, true);
    return hit && hit->portalAperture ? std::optional { hit->cell } : std::nullopt;
}

std::optional<GridPosition3> IsoScenePreparer::pickGridCellOnPlane(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent, int layer)
{
    if (layer < 0 ||
        !(pixelPosition.x >= 0.0f && pixelPosition.y >= 0.0f &&
            pixelPosition.x < outputExtent.x && pixelPosition.y < outputExtent.y)) {
        return std::nullopt;
    }
    const Vec2 clip {
        2.0f * pixelPosition.x / outputExtent.x - 1.0f,
        1.0f - 2.0f * pixelPosition.y / outputExtent.y,
    };
    const auto point = isoScene::worldPointOnIsoPlane(
        scene.isoLayout, scene.renderExtent, clip, static_cast<float>(layer) + 1.0f);
    if (!point) return std::nullopt;
    const double x = std::floor(static_cast<double>(point->x));
    const double y = std::floor(static_cast<double>(point->y));
    constexpr double minCoordinate = std::numeric_limits<int>::min();
    constexpr double maxCoordinate = std::numeric_limits<int>::max();
    if (!(x >= minCoordinate && x <= maxCoordinate && y >= minCoordinate && y <= maxCoordinate)) {
        return std::nullopt;
    }
    return GridPosition3 { static_cast<int>(x), static_cast<int>(y), layer };
}

std::optional<Vec3> IsoScenePreparer::pickGroundPoint(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent)
{
    if (outputExtent.x <= 0.0f || outputExtent.y <= 0.0f) {
        return std::nullopt;
    }

    std::optional<Vec3> picked;
    float pickedDepth = std::numeric_limits<float>::max();
    // Every face, not just scene.pickFaceIndices: that list excludes editor
    // previews, which is right for tile editing but wrong here. Ground on a
    // layer other than the active one is drawn as a preview, and painting its
    // texture has nothing to do with which tile layer is being edited - the
    // ground you can see is the ground you can paint.
    const auto considerFace = [&](const PreparedIsoFace& face) {
        // Only splattable tops are paintable. Block sides, non-ground tiles
        // and the editor's invisible pick planes all carry a different
        // material, and a brush stroke on them has nowhere to go.
        if (face.material != PreparedSurfaceMaterial::GroundSplat) return;
        const PixelFace pixels(scene, face, outputExtent);
        const auto hit = pixels.hit(pixelPosition);
        if (!hit || hit->depth >= pickedDepth) return;
        if (const auto point = pixels.worldPoint(*hit)) {
            picked = point;
            pickedDepth = hit->depth;
        }
    };
    for (const PreparedIsoFace& face : scene.isoFaces) {
        considerFace(face);
    }
    visitGroundChunkPickFaces(scene, considerFace);
    return picked;
}

} // namespace sokoban
