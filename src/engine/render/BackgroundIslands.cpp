#include "engine/render/BackgroundIslands.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/render/BackgroundIslandCatalog.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sokoban {
namespace {

namespace catalog = backgroundIslandCatalog;

constexpr std::size_t islandKinds = catalog::islands.size();
constexpr std::size_t bodyModel = 0;
constexpr std::size_t rocksModel = bodyModel + islandKinds;
constexpr std::size_t farModel = rocksModel + islandKinds;
constexpr std::size_t greenTreeModel = farModel + islandKinds;
constexpr std::size_t rimTreeModel = greenTreeModel + catalog::greenTrees.size();
constexpr std::size_t goldTreeModel = rimTreeModel + 1;
static_assert(goldTreeModel + catalog::goldTrees.size() == backgroundIslandModelCount);

constexpr float twoPi = 6.28318530718f;

// The widest island of the kit, at scale one.
constexpr float widestRadius = [] {
    float widest = 0.0f;
    for (const catalog::Island& island : catalog::islands) {
        widest = std::max(widest, island.radius);
    }
    return widest;
}();
// The way out of a column across each of its sides, in the order an anchor
// gives how far the ground falls along them.
constexpr std::array<Vec2, 4> sideOut { { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f } } };

// The world grid of one layer of islands: a square lattice with at most one
// island a cell.
struct Lattice {
    float cell;
    uint32_t salt;
};
constexpr std::array<Lattice, backgroundIslandLayers.size()> lattices { {
    { 34.0f, 0x51ed270bU },
    { 46.0f, 0x9e3779b9U },
} };
// The most islands one layer puts in a view. A view wide enough to hold more
// keeps the ones nearest its middle.
constexpr std::size_t mostIslandsPerLayer = 10;
// How far from the eye a ray that barely looks down is followed.
constexpr float farthestReach = 600.0f;

uint32_t mix(uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    value *= 0x846ca68bU;
    value ^= value >> 16;
    return value;
}

// A stream of numbers in [0, 1) that depends on nothing but its key.
class Random {
public:
    explicit Random(uint32_t key) : state_(mix(key ^ 0x2545f491U)) {}

    float next()
    {
        state_ = mix(state_ + 0x9e3779b9U);
        return static_cast<float>(state_ >> 8) * (1.0f / 16777216.0f);
    }

    float between(float low, float high) { return low + (high - low) * next(); }

private:
    uint32_t state_;
};

uint32_t cellKey(uint32_t seed, uint32_t salt, int32_t x, int32_t y)
{
    return mix(mix(seed ^ salt) ^ (static_cast<uint32_t>(x) * 0x8da6b343U) ^
        (static_cast<uint32_t>(y) * 0xd8163841U));
}

// Turned about Z, scaled evenly and moved: all an island or a tree needs.
Mat4 placed(Vec3 position, float yaw, float scale)
{
    Mat4 result = mat4Identity;
    const float cosine = std::cos(yaw) * scale;
    const float sine = std::sin(yaw) * scale;
    result.values[0] = cosine;
    result.values[1] = sine;
    result.values[4] = -sine;
    result.values[5] = cosine;
    result.values[10] = scale;
    result.values[12] = position.x;
    result.values[13] = position.y;
    result.values[14] = position.z;
    return result;
}

struct Footprint {
    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();
    Vec2 middle {};
    bool valid = false;
};

// The part of the plane at `height` the view covers.
Footprint footprintAt(const BackgroundIslandView& view, float height)
{
    Footprint result;
    if (view.eye.z <= height) {
        return result;
    }
    Vec2 sum {};
    for (const Vec3 ray : view.cornerRays) {
        const float fall = std::min(ray.z, -0.02f);
        const float distance = std::min((height - view.eye.z) / fall, farthestReach);
        const float x = view.eye.x + ray.x * distance;
        const float y = view.eye.y + ray.y * distance;
        result.minX = std::min(result.minX, x);
        result.minY = std::min(result.minY, y);
        result.maxX = std::max(result.maxX, x);
        result.maxY = std::max(result.maxY, y);
        sum.x += x;
        sum.y += y;
    }
    result.middle = { sum.x * 0.25f, sum.y * 0.25f };
    result.valid = true;
    return result;
}

struct Island {
    Vec3 position {};
    float yaw = 0.0f;
    float scale = 1.0f;
    float seed = 0.0f;
    uint32_t kind = 0;
    uint32_t key = 0;
    float distanceFromMiddle = 0.0f;
    bool farCopy = false;
};

void addTrees(
    const Island& island,
    const Mat4& worldFromIsland,
    const BackgroundIslandSettings& settings,
    Vec4 sphere,
    std::vector<BackgroundIslandDraw>& draws)
{
    const catalog::Island& source = catalog::islands[island.kind];
    // One island is thinly wooded and the next thickly, and the trees of
    // each gather toward one side of it, so that the stone shows through
    // somewhere and no two islands of a kind are wooded alike.
    Random character(mix(island.key ^ 0x3c6ef372U));
    const float share = settings.treeShare * character.between(0.45f, 1.35f);
    const float groveTurn = character.next() * twoPi;
    for (uint32_t index = 0; index < source.anchorCount; ++index) {
        const catalog::Anchor& anchor = source.anchors[index];
        Random random(mix(island.key ^ 0x7f4a7c15U) + index * 0x632be5abU);
        const float toward = 0.5f + 0.5f *
            std::cos(std::atan2(anchor.y, anchor.x) - groveTurn);
        if (random.next() >= share * (0.35f + 1.3f * toward)) {
            continue;
        }
        // A tree's roots are its own: they run from its trunk toward its
        // +X, turn down `rootReach` away and hang. So a tree stands that
        // far from an edge of its column and faces it, and its roots lie
        // over the edge and down the stone under it. An edge the ground
        // falls away along is taken if the column has one, the further
        // the fall the likelier; otherwise any, and the roots go into the
        // stone next door. tools/make_background_islands.py stands the
        // far copies' trees the same way.
        float open = 0.0f;
        for (const float drop : anchor.drop) {
            open += drop >= catalog::openDrop ? drop : 0.0f;
        }
        std::size_t side = std::min<std::size_t>(
            static_cast<std::size_t>(random.next() * 4.0f), 3);
        if (open > 0.0f) {
            float pick = random.next() * open;
            for (std::size_t candidate = 0; candidate < sideOut.size(); ++candidate) {
                if (anchor.drop[candidate] < catalog::openDrop) {
                    continue;
                }
                side = candidate;
                pick -= anchor.drop[candidate];
                if (pick < 0.0f) {
                    break;
                }
            }
        }
        std::size_t model = greenTreeModel +
            std::min<std::size_t>(static_cast<std::size_t>(random.next() *
                    static_cast<float>(catalog::greenTrees.size())),
                catalog::greenTrees.size() - 1);
        if (anchor.gold && random.next() < 0.7f) {
            model = goldTreeModel + (random.next() < 0.5f ? 0U : 1U);
        } else if (anchor.rim && open > 0.0f && random.next() < 0.6f) {
            // The rim tree leans the way its roots go: out over the edge.
            model = rimTreeModel;
        }
        const float scale = random.between(1.05f, 1.60f) * source.cell;
        const Vec2 out = sideOut[side];
        const float back = anchor.half - catalog::rootReach * scale;
        // Anywhere along the edge that leaves the roots on it.
        const float aside = random.between(-1.0f, 1.0f) *
            std::max(anchor.half - 0.38f * source.cell, 0.0f);
        const float dx = out.x * back - out.y * aside;
        const float dy = out.y * back + out.x * aside;
        draws.push_back({
            .model = static_cast<uint32_t>(model),
            .worldFromModel = worldFromIsland * placed(
                { anchor.x + dx, anchor.y + dy,
                  anchor.z + anchor.leanX * dx + anchor.leanY * dy },
                static_cast<float>(side) * (twoPi * 0.25f), scale),
            .seed = island.seed,
            .scale = island.scale * scale,
            .sphere = sphere,
        });
    }
}

// Everything an island is drawn from: its body and rocks and a draw for
// each tree, or its one merged model, and its place among the mist.
void emit(
    const Island& island,
    const BackgroundIslandSettings& settings,
    BackgroundIslandField& field)
{
    const catalog::Island& source = catalog::islands[island.kind];
    const Mat4 worldFromIsland = placed(island.position, island.yaw, island.scale);
    const Vec4 sphere {
        island.position.x, island.position.y, island.position.z,
        source.radius * island.scale,
    };
    ++field.islandCount;
    if (field.mistSphereCount < field.mistSpheres.size()) {
        field.mistSpheres[field.mistSphereCount++] = sphere;
    }
    if (island.farCopy) {
        field.draws.push_back({
            .model = static_cast<uint32_t>(farModel + island.kind),
            .worldFromModel = worldFromIsland,
            .seed = island.seed,
            .scale = island.scale,
            .sphere = sphere,
        });
        return;
    }
    field.draws.push_back({
        .model = static_cast<uint32_t>(bodyModel + island.kind),
        .worldFromModel = worldFromIsland,
        .seed = island.seed,
        .scale = island.scale,
        .sphere = sphere,
    });
    field.draws.push_back({
        .model = static_cast<uint32_t>(rocksModel + island.kind),
        .worldFromModel = worldFromIsland,
        .seed = island.seed,
        .scale = island.scale,
        .sphere = sphere,
    });
    addTrees(island, worldFromIsland, settings, sphere, field.draws);
}

// Whether a ball can show in the view: on the inner side of each of the
// four planes through the eye and two neighbouring corner rays.
bool inView(const BackgroundIslandView& view, Vec3 centre, float radius)
{
    const Vec3 middle = view.cornerRays[0] + view.cornerRays[1] +
        view.cornerRays[2] + view.cornerRays[3];
    const Vec3 toCentre = centre - view.eye;
    for (std::size_t corner = 0; corner < view.cornerRays.size(); ++corner) {
        Vec3 normal = cross(view.cornerRays[corner],
            view.cornerRays[(corner + 1) % view.cornerRays.size()]);
        const float length = std::sqrt(dot(normal, normal));
        if (length < 1.0e-6f) {
            continue;
        }
        normal = normal * (1.0f / length);
        if (dot(normal, middle) < 0.0f) {
            normal = normal * -1.0f;
        }
        if (dot(normal, toCentre) < -radius) {
            return false;
        }
    }
    return true;
}

} // namespace

const std::array<std::string_view, backgroundIslandModelCount>&
backgroundIslandModelNames()
{
    static const std::array<std::string_view, backgroundIslandModelCount> names = [] {
        std::array<std::string_view, backgroundIslandModelCount> result {};
        for (std::size_t kind = 0; kind < islandKinds; ++kind) {
            result[bodyModel + kind] = catalog::islands[kind].body;
            result[rocksModel + kind] = catalog::islands[kind].rocks;
            result[farModel + kind] = catalog::islands[kind].farCopy;
        }
        for (std::size_t tree = 0; tree < catalog::greenTrees.size(); ++tree) {
            result[greenTreeModel + tree] = catalog::greenTrees[tree];
        }
        result[rimTreeModel] = catalog::rimTree;
        for (std::size_t tree = 0; tree < catalog::goldTrees.size(); ++tree) {
            result[goldTreeModel + tree] = catalog::goldTrees[tree];
        }
        return result;
    }();
    return names;
}

BackgroundIslandModels resolveBackgroundIslandModels(const AssetManifest& manifest)
{
    BackgroundIslandModels models {};
    const auto& names = backgroundIslandModelNames();
    for (std::size_t index = 0; index < names.size(); ++index) {
        models[index] = manifest.findModelIdByName(names[index]).value_or(cubeModel);
    }
    return models;
}

std::size_t backgroundIslandKindCount()
{
    return islandKinds;
}

BackgroundIslandExtent backgroundIslandExtent(std::size_t kind)
{
    if (kind >= islandKinds) {
        return {};
    }
    const catalog::Island& source = catalog::islands[kind];
    return { source.radius, source.peak, source.keelDepth };
}

void expandBackgroundIslands(
    std::span<const BackgroundIsland> islands,
    const BackgroundIslandView& view,
    float seconds,
    const BackgroundIslandSettings& settings,
    BackgroundIslandField& field)
{
    field.draws.clear();
    field.mistSphereCount = 0;
    field.islandCount = 0;
    for (const BackgroundIsland& baked : islands) {
        if (baked.kind >= islandKinds) {
            continue;
        }
        // What the bake left to the moment: the beat the island rises and
        // falls on and the number its rocks drift by.
        Random random(mix(baked.key ^ 0x1f83d9abU));
        Island island {
            .position = baked.position,
            .yaw = baked.yawDegrees * (twoPi / 360.0f),
            .scale = baked.scale,
            .seed = random.next(),
            .kind = baked.kind,
            .key = baked.key,
            .farCopy = baked.farCopy,
        };
        island.position.z += settings.bob *
            std::sin(seconds * random.between(0.12f, 0.22f) + random.next() * twoPi);
        // Peak, keel, trees and drifting rocks all lie within this of the
        // middle of the rim.
        const catalog::Island& source = catalog::islands[island.kind];
        const float reach = source.radius * island.scale * 2.5f + 6.0f;
        if (!inView(view, island.position, reach)) {
            continue;
        }
        emit(island, settings, field);
    }
}

void placeBackgroundIslands(
    uint32_t seed,
    const BackgroundIslandView& view,
    float seconds,
    const BackgroundIslandSettings& settings,
    BackgroundIslandField& field)
{
    field.draws.clear();
    field.mistSphereCount = 0;
    field.islandCount = 0;

    // The islands kept, layer after layer and the nearest of each first. A
    // fixed array: this runs for every pass that draws the sky.
    std::array<Island, backgroundIslandLayers.size() * mostIslandsPerLayer> islands {};
    std::size_t islandCount = 0;
    for (std::size_t layerIndex = 0; layerIndex < backgroundIslandLayers.size(); ++layerIndex) {
        const BackgroundIslandLayer& layer = backgroundIslandLayers[layerIndex];
        const Lattice& lattice = lattices[layerIndex];
        const Footprint footprint = footprintAt(view, (layer.top + layer.bottom) * 0.5f);
        if (!footprint.valid) {
            continue;
        }
        const float density = layer.farCopies ? settings.farDensity : settings.density;
        // An island reaches past its cell's place by its own radius.
        const float margin = 9.0f * layer.largest;
        const auto firstX = static_cast<int32_t>(std::floor((footprint.minX - margin) / lattice.cell));
        const auto lastX = static_cast<int32_t>(std::floor((footprint.maxX + margin) / lattice.cell));
        const auto firstY = static_cast<int32_t>(std::floor((footprint.minY - margin) / lattice.cell));
        const auto lastY = static_cast<int32_t>(std::floor((footprint.maxY + margin) / lattice.cell));
        if (lastX - firstX > 64 || lastY - firstY > 64) {
            continue;
        }
        const std::size_t firstOfLayer = islandCount;
        for (int32_t y = firstY; y <= lastY; ++y) {
            for (int32_t x = firstX; x <= lastX; ++x) {
                const uint32_t key = cellKey(seed, lattice.salt, x, y);
                Random random(key);
                if (random.next() >= density) {
                    continue;
                }
                Island island;
                island.key = key;
                island.farCopy = layer.farCopies;
                // An island keeps far enough from the sides of its cell
                // that the widest two of a layer, in cells side by side,
                // cannot touch.
                const float edge = std::clamp(
                    widestRadius * layer.largest * 1.1f / lattice.cell, 0.2f, 0.45f);
                island.position.x = (static_cast<float>(x) + random.between(edge, 1.0f - edge)) * lattice.cell;
                island.position.y = (static_cast<float>(y) + random.between(edge, 1.0f - edge)) * lattice.cell;
                island.position.z = random.between(layer.bottom, layer.top);
                island.kind = std::min<uint32_t>(
                    static_cast<uint32_t>(random.next() * static_cast<float>(islandKinds)),
                    static_cast<uint32_t>(islandKinds) - 1U);
                island.yaw = random.next() * twoPi;
                island.scale = random.between(layer.smallest, layer.largest);
                island.seed = random.next();
                // Each island rises and falls on its own slow beat.
                island.position.z += settings.bob *
                    std::sin(seconds * random.between(0.12f, 0.22f) + random.next() * twoPi);
                const float dx = island.position.x - footprint.middle.x;
                const float dy = island.position.y - footprint.middle.y;
                island.distanceFromMiddle = std::sqrt(dx * dx + dy * dy);
                // Keep the layer's nearest to the middle of the view, in
                // order: a place among them, and the farthest falls out.
                std::size_t place = islandCount;
                while (place > firstOfLayer &&
                    islands[place - 1].distanceFromMiddle > island.distanceFromMiddle) {
                    --place;
                }
                if (place >= firstOfLayer + mostIslandsPerLayer) {
                    continue;
                }
                if (islandCount < firstOfLayer + mostIslandsPerLayer) {
                    ++islandCount;
                }
                for (std::size_t index = islandCount - 1; index > place; --index) {
                    islands[index] = islands[index - 1];
                }
                islands[place] = island;
            }
        }
    }

    for (std::size_t index = 0; index < islandCount; ++index) {
        emit(islands[index], settings, field);
    }
}

} // namespace sokoban
