#include "TestAssetRoot.hpp"
#include "TestHarness.hpp"

#include "engine/render/GltfMesh.hpp"
#include "engine/render/SceneConfig.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

using sokoban::MeshData;
using sokoban::MeshVertex;
using sokoban::Vec3;

struct Bounds {
    Vec3 minimum {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
    };
    Vec3 maximum {
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
    };
};

Bounds boundsOf(const MeshData& mesh)
{
    Bounds bounds;
    for (const MeshVertex& vertex : mesh.vertices) {
        bounds.minimum.x = std::min(bounds.minimum.x, vertex.position.x);
        bounds.minimum.y = std::min(bounds.minimum.y, vertex.position.y);
        bounds.minimum.z = std::min(bounds.minimum.z, vertex.position.z);
        bounds.maximum.x = std::max(bounds.maximum.x, vertex.position.x);
        bounds.maximum.y = std::max(bounds.maximum.y, vertex.position.y);
        bounds.maximum.z = std::max(bounds.maximum.z, vertex.position.z);
    }
    return bounds;
}

bool near(float value, float expected, float tolerance = 0.0001f)
{
    return std::abs(value - expected) <= tolerance;
}

bool hasVertexNear(
    const MeshData& mesh,
    uint32_t material,
    float x,
    float y,
    float z,
    float tolerance)
{
    return std::ranges::any_of(mesh.vertices, [&](const MeshVertex& vertex) {
        return vertex.materialIndex == material &&
            std::abs(vertex.position.x - x) <= tolerance &&
            std::abs(vertex.position.y - y) <= tolerance &&
            std::abs(vertex.position.z - z) <= tolerance;
    });
}

MeshData loadMinecartModel(std::string_view file)
{
    return sokoban::loadGltfMesh(
        testAssetRoot() / "custom/pbr/models" / file,
        { .preserveSourceScale = true });
}

void checkCommonMeshInvariants(const MeshData& mesh, std::size_t materialCount)
{
    CHECK(!mesh.vertices.empty());
    CHECK(!mesh.indices.empty());
    CHECK(mesh.indices.size() % 3 == 0);
    CHECK(mesh.materials.size() == materialCount);
    for (const MeshVertex& vertex : mesh.vertices) {
        CHECK(std::isfinite(vertex.position.x));
        CHECK(std::isfinite(vertex.position.y));
        CHECK(std::isfinite(vertex.position.z));
        CHECK(std::isfinite(vertex.normal.x));
        CHECK(std::isfinite(vertex.normal.y));
        CHECK(std::isfinite(vertex.normal.z));
        CHECK(vertex.materialIndex < mesh.materials.size());
    }
    for (uint32_t index : mesh.indices) {
        CHECK(index < mesh.vertices.size());
    }
}

// Rails fill the surface tile vertically. The handcar uses unscaled world
// units, so its wheels must sit on this same crown after the rail is scaled.
constexpr float railCrown = 0.8f;

void checkRailEnds(const MeshData& mesh, bool corner)
{
    for (float center : { 0.32f, 0.68f }) {
        for (float edge : { center - 0.03f, center + 0.03f }) {
            CHECK(hasVertexNear(mesh, 0, edge, 0.0f, railCrown, 0.0001f));
            if (corner) {
                CHECK(hasVertexNear(mesh, 0, 0.0f, edge, railCrown, 0.0001f));
            } else {
                CHECK(hasVertexNear(mesh, 0, edge, 1.0f, railCrown, 0.0001f));
            }
        }
    }
}

void testStraightRail()
{
    TEST("straight rail");
    const MeshData mesh = loadMinecartModel("MinecartRailStraight.glb");
    checkCommonMeshInvariants(mesh, 1);
    const Bounds bounds = boundsOf(mesh);
    CHECK(bounds.minimum.x >= 0.0f && bounds.maximum.x <= 1.0f);
    CHECK(near(bounds.minimum.y, 0.0f));
    CHECK(near(bounds.maximum.y, 1.0f));
    CHECK(near(bounds.minimum.z, 0.0f));
    CHECK(near(bounds.maximum.z, 1.0f));
    checkRailEnds(mesh, false);
}

void testCornerRail()
{
    TEST("corner rail");
    const MeshData mesh = loadMinecartModel("MinecartRailCorner.glb");
    checkCommonMeshInvariants(mesh, 1);
    const Bounds bounds = boundsOf(mesh);
    CHECK(bounds.minimum.x >= -0.0001f && bounds.maximum.x <= 1.0f);
    CHECK(bounds.minimum.y >= -0.0001f && bounds.maximum.y <= 1.0f);
    CHECK(near(bounds.minimum.z, 0.0f));
    CHECK(near(bounds.maximum.z, 1.0f));

    // The shared base corner is north-west: one end meets the north-facing
    // straight at y=0 and the other meets the west-facing straight at x=0.
    // TileTypes rotates this source mesh for the other three connector masks.
    checkRailEnds(mesh, true);
}

void testStopRail()
{
    TEST("stop rail");
    const MeshData mesh = loadMinecartModel("MinecartRailStop.glb");
    checkCommonMeshInvariants(mesh, 2);
    const Bounds bounds = boundsOf(mesh);
    CHECK(bounds.minimum.x >= 0.0f && bounds.maximum.x <= 1.0f);
    CHECK(near(bounds.minimum.y, 0.0f));
    CHECK(near(bounds.maximum.y, 1.0f));
    CHECK(near(bounds.minimum.z, 0.0f));
    CHECK(near(bounds.maximum.z, 1.0f));
    checkRailEnds(mesh, false);
    CHECK(hasVertexNear(mesh, 1, 0.50f, 0.50f, 0.97f, 0.10f));
    const auto& stopMaterial = mesh.materials.at(1);
    CHECK(stopMaterial.baseColorFactor.x >= 0.95f);
    CHECK(stopMaterial.baseColorFactor.y <= 0.05f);
    CHECK(stopMaterial.baseColorFactor.z <= 0.05f);
    CHECK(stopMaterial.emissiveFactor.x >= 0.15f);
}

void testHandcar()
{
    TEST("platform cart");
    const MeshData mesh = loadMinecartModel("MinecartHandcar.glb");
    checkCommonMeshInvariants(mesh, 2);
    const Bounds bounds = boundsOf(mesh);
    CHECK(bounds.minimum.x >= 0.0f && bounds.maximum.x <= 1.0f);
    CHECK(bounds.minimum.y >= 0.0f && bounds.maximum.y <= 1.0f);
    const float contact = railCrown * sokoban::config::surfaceEntityHeight;
    CHECK(near(bounds.minimum.z, contact));
    CHECK(near(bounds.maximum.z, 0.335f));

    // The central enamel takes the link color. Everything else keeps its paint.
    CHECK(hasVertexNear(mesh, 1, 0.5f, 0.5f, 0.335f, 0.08f));
    CHECK(mesh.materials.at(0).emissiveFactor.x == 0.0f);
    const auto glow = mesh.materials.at(1).emissiveFactor;
    CHECK(glow.x > 0.0f && near(glow.x, glow.y) && near(glow.y, glow.z));

    // Both edges of each wheel tread straddle the gauge at contact height.
    for (float x : { 0.32f, 0.68f }) {
        for (float y : { 0.27f, 0.73f }) {
            CHECK(hasVertexNear(mesh, 0, x - 0.055f, y, contact, 0.0001f));
            CHECK(hasVertexNear(mesh, 0, x + 0.055f, y, contact, 0.0001f));
        }
    }
}

} // namespace

int main()
{
    testStraightRail();
    testCornerRail();
    testStopRail();
    testHandcar();

    if (failures == 0) {
        std::cout << "MinecartAssetTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "MinecartAssetTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
