#include "engine/render/BackgroundIslands.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/render/BackgroundIslandCatalog.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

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
constexpr std::size_t pondModel = goldTreeModel + catalog::goldTrees.size();
static_assert(pondModel + 1 == backgroundIslandModelCount);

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

// The names of a biome's models are the kit's own behind this. In the order
// of IslandBiome.
constexpr std::array<std::string_view, islandBiomeNames.size()> modelPrefixes { {
    "", "Meadow", "Autumn", "Highland", "Snow", "Frozen", "Desert", "Canyon",
    "Volcanic", "Beach", "Jungle", "Bog", "Marble",
} };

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
// The share of a biome's plants that are of its two small kinds.
constexpr float smallPlantShare = 0.24f;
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

// The water goes on falling this far past the foot of the wall under its
// pond, in the model's tiles, thinning into mist as it goes.
constexpr float waterfallTail = 2.6f;
// A pond empties over a side only if that side looks toward the viewer by
// at least this, as the cosine of the angle between the way out of it and
// the way to the viewer over the ground. A fall on the far side of its
// island is a fall nobody sees.
constexpr float waterfallLeastFacing = 0.45f;

// Which way the viewer is from the scene, over the ground: the opposite of
// the way the middle of the view looks. Nothing when it looks straight down.
Vec2 towardViewer(const BackgroundIslandView& view)
{
    const Vec3 middle = view.cornerRays[0] + view.cornerRays[1] +
        view.cornerRays[2] + view.cornerRays[3];
    const float flat = std::sqrt(middle.x * middle.x + middle.y * middle.y);
    if (flat < 1.0e-4f * std::max(std::abs(middle.z), 1.0e-6f)) {
        return {};
    }
    return { -middle.x / flat, -middle.y / flat };
}

struct WaterfallPlace {
    uint32_t anchor = 0;
    std::size_t side = 0;
};

// Where an island's pond lies and which side it empties over, if the island
// has a waterfall. Whether it has is the island's own, by its key: raising
// the share gives more islands one and takes none away. The place is one of
// the few the catalogue gives the island's kind, and the island's own among
// those the viewer can see: the squarer a side faces the viewer (most of
// all), the higher the wall under it and the nearer it is to them, the
// likelier. An island none of whose places looks the viewer's way has none.
std::optional<WaterfallPlace> waterfallPlace(
    const Island& island, Vec2 viewer, float share)
{
    Random random(mix(island.key ^ 0xa54ff53aU));
    if (random.next() >= share) {
        return std::nullopt;
    }
    const catalog::Island& source = catalog::islands[island.kind];
    const float cosine = std::cos(island.yaw);
    const float sine = std::sin(island.yaw);
    const bool fromAbove = viewer.x == 0.0f && viewer.y == 0.0f;
    const auto weight = [&](const catalog::Pond& pond) {
        const catalog::Anchor& anchor = source.anchors[pond.anchor];
        const float wall = anchor.drop[pond.side];
        if (wall <= 0.0f) {
            return 0.0f;
        }
        if (fromAbove) {
            return wall;
        }
        const Vec2 out = sideOut[pond.side];
        const float facing = (out.x * cosine - out.y * sine) * viewer.x +
            (out.x * sine + out.y * cosine) * viewer.y;
        if (facing < waterfallLeastFacing) {
            return 0.0f;
        }
        // Where the edge is across the island, from its far side to its
        // near one.
        const float edgeX = anchor.x + out.x * anchor.half;
        const float edgeY = anchor.y + out.y * anchor.half;
        const float near = ((edgeX * cosine - edgeY * sine) * viewer.x +
            (edgeX * sine + edgeY * cosine) * viewer.y) / source.radius;
        return wall * facing * facing *
            (0.35f + std::clamp(0.5f + 0.5f * near, 0.0f, 1.0f));
    };
    float total = 0.0f;
    for (uint32_t index = 0; index < source.pondCount; ++index) {
        total += weight(source.ponds[index]);
    }
    if (total <= 0.0f) {
        return std::nullopt;
    }
    float pick = random.next() * total;
    std::optional<WaterfallPlace> place;
    for (uint32_t index = 0; index < source.pondCount; ++index) {
        const float own = weight(source.ponds[index]);
        if (own <= 0.0f) {
            continue;
        }
        place = WaterfallPlace { source.ponds[index].anchor, source.ponds[index].side };
        pick -= own;
        if (pick < 0.0f) {
            break;
        }
    }
    return place;
}

// The pond on its column, its gap toward the side it empties over, and the
// fall that begins where the pond's water ends, if anything runs in it.
void addWaterfall(
    const Island& island,
    const Mat4& worldFromIsland,
    WaterfallPlace place,
    IslandBiome biome,
    Vec4 sphere,
    BackgroundIslandField& field)
{
    const catalog::Island& source = catalog::islands[island.kind];
    const catalog::Anchor& anchor = source.anchors[place.anchor];
    const Vec2 out = sideOut[place.side];
    const float yaw = static_cast<float>(place.side) * (twoPi * 0.25f);
    // The pond is level, whatever the lean of the top under it: it stands
    // at the height of the middle of the top, and its bank is sunk deep
    // enough to meet the ground all round.
    field.draws.push_back({
        .model = static_cast<uint32_t>(pondModel),
        .worldFromModel = worldFromIsland *
            placed({ anchor.x, anchor.y, anchor.z }, yaw, anchor.half),
        .seed = island.seed,
        .scale = island.scale * anchor.half,
        .sphere = sphere,
    });
    if (backgroundIslandLiquid(biome) == BackgroundIslandLiquid::None) {
        return;
    }
    // The pond's water runs out through the gap, over the edge and a
    // little way down: the fall takes it up there.
    const float reach = anchor.half * (1.0f + catalog::pondLip);
    field.waterfalls.push_back({
        .worldFromFall = worldFromIsland * placed(
            { anchor.x + out.x * reach, anchor.y + out.y * reach,
              anchor.z + anchor.half * (catalog::pondWater - catalog::pondLipDrop) },
            yaw, 1.0f),
        .seed = island.seed,
        // From there to the foot of the wall, and the tail past it.
        .fall = anchor.drop[place.side] + waterfallTail,
        .width = 2.0f * catalog::pondSpill * anchor.half,
        .sphere = sphere,
    });
}

void addTrees(
    const Island& island,
    const Mat4& worldFromIsland,
    const BackgroundIslandSettings& settings,
    Vec4 sphere,
    std::optional<WaterfallPlace> waterfall,
    FrameArray<BackgroundIslandDraw>& draws)
{
    const catalog::Island& source = catalog::islands[island.kind];
    // One island is thinly wooded and the next thickly, and the trees of
    // each gather toward one side of it, so that the stone shows through
    // somewhere and no two islands of a kind are wooded alike.
    Random character(mix(island.key ^ 0x3c6ef372U));
    const float share = settings.treeShare * character.between(0.45f, 1.35f);
    const float groveTurn = character.next() * twoPi;
    for (uint32_t index = 0; index < source.anchorCount; ++index) {
        // No tree stands in the pond a waterfall pours from.
        if (waterfall && waterfall->anchor == index) {
            continue;
        }
        const catalog::Anchor& anchor = source.anchors[index];
        // By the column's own number, not its place in the list: an island
        // keeps its trees when the kit changes round them.
        Random random(mix(island.key ^ 0x7f4a7c15U) + anchor.tree * 0x632be5abU);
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
        const float choice = random.next();
        // The last two of a biome's plants are no golden trees but its small
        // growth, a barrel cactus or a toadstool, and grow anywhere among
        // the others.
        const float tall = settings.biome == IslandBiome::Woodland ? 1.0f : 1.0f - smallPlantShare;
        std::size_t model = greenTreeModel +
            std::min<std::size_t>(static_cast<std::size_t>(choice / tall *
                    static_cast<float>(catalog::greenTrees.size())),
                catalog::greenTrees.size() - 1);
        if (choice >= tall) {
            model = goldTreeModel + (choice - tall < smallPlantShare * 0.5f ? 0U : 1U);
        }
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
        // Nor does one stand so near the pond's column that it would hang
        // over the water.
        if (waterfall) {
            const catalog::Anchor& pond = source.anchors[waterfall->anchor];
            const float away = std::max(std::abs(anchor.x + dx - pond.x),
                std::abs(anchor.y + dy - pond.y)) - pond.half;
            if (away < catalog::pondClear) {
                continue;
            }
        }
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
// each tree, or its one merged model; its pond and its waterfall if it has
// them, the pond last of its draws; and its place among the mist. `viewer`
// is towardViewer of the view it is seen in.
void emit(
    const Island& island,
    const BackgroundIslandSettings& settings,
    Vec2 viewer,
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
    const std::optional<WaterfallPlace> waterfall =
        waterfallPlace(island, viewer, settings.waterfallShare);
    if (island.farCopy) {
        field.draws.push_back({
            .model = static_cast<uint32_t>(farModel + island.kind),
            .worldFromModel = worldFromIsland,
            .seed = island.seed,
            .scale = island.scale,
            .sphere = sphere,
        });
        // A far copy's trees are part of its one model; the kit stands none
        // of them where a pond may lie.
        if (waterfall) {
            addWaterfall(island, worldFromIsland, *waterfall, settings.biome, sphere, field);
        }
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
    addTrees(island, worldFromIsland, settings, sphere, waterfall, field.draws);
    if (waterfall) {
        addWaterfall(island, worldFromIsland, *waterfall, settings.biome, sphere, field);
    }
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

// The most islands a field is filled with: a level's baked ones, or the
// world grid's.
constexpr std::size_t mostIslands = std::max(
    backgroundIslandBakeCapacity, backgroundIslandLayers.size() * mostIslandsPerLayer);

// The most draws there are for one: its body, its rocks, its pond and a tree
// on each of its columns.
constexpr std::size_t mostDrawsPerIsland = [] {
    std::size_t anchors = 0;
    for (const catalog::Island& island : catalog::islands) {
        anchors = std::max<std::size_t>(anchors, island.anchorCount);
    }
    return anchors + 3;
}();

} // namespace

BackgroundIslandField::BackgroundIslandField(FrameArena& arena)
    : draws(arena, mostIslands * mostDrawsPerIsland)
    , waterfalls(arena, mostIslands)
{
}

std::size_t backgroundIslandFieldArenaBytes()
{
    return arenaBytesFor<BackgroundIslandDraw>(mostIslands * mostDrawsPerIsland) +
        arenaBytesFor<BackgroundIslandWaterfall>(mostIslands);
}

const std::array<std::string_view, backgroundIslandModelCount>&
backgroundIslandModelNames(IslandBiome biome)
{
    using Names = std::array<std::string_view, backgroundIslandModelCount>;
    static const Names kit = [] {
        Names result {};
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
        result[pondModel] = catalog::pond;
        return result;
    }();
    // Written out once: a frame's builder asks for a biome's every frame.
    static const auto written = [] {
        std::array<std::array<std::string, backgroundIslandModelCount>, modelPrefixes.size()> result;
        for (std::size_t dressed = 0; dressed < result.size(); ++dressed) {
            for (std::size_t model = 0; model < kit.size(); ++model) {
                result[dressed][model].append(modelPrefixes[dressed]).append(kit[model]);
            }
        }
        return result;
    }();
    static const auto names = [] {
        std::array<Names, modelPrefixes.size()> result {};
        for (std::size_t dressed = 0; dressed < result.size(); ++dressed) {
            std::ranges::copy(written[dressed], result[dressed].begin());
        }
        return result;
    }();
    return names[static_cast<std::size_t>(biome)];
}

BackgroundIslandLiquid backgroundIslandLiquid(IslandBiome biome)
{
    switch (biome) {
    case IslandBiome::Volcanic:
        return BackgroundIslandLiquid::Lava;
    case IslandBiome::Bog:
        return BackgroundIslandLiquid::BogWater;
    case IslandBiome::Jungle:
        return BackgroundIslandLiquid::JungleWater;
    case IslandBiome::Snow:
    case IslandBiome::Frozen:
    case IslandBiome::Desert:
    case IslandBiome::Canyon:
        return BackgroundIslandLiquid::None;
    default:
        return BackgroundIslandLiquid::Water;
    }
}

BackgroundIslandModels resolveBackgroundIslandModels(
    const AssetManifest& manifest, IslandBiome biome)
{
    BackgroundIslandModels models {};
    const auto& names = backgroundIslandModelNames(biome);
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
    field.waterfalls.clear();
    field.mistSphereCount = 0;
    field.islandCount = 0;
    const Vec2 viewer = towardViewer(view);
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
        emit(island, settings, viewer, field);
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
    field.waterfalls.clear();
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

    const Vec2 viewer = towardViewer(view);
    for (std::size_t index = 0; index < islandCount; ++index) {
        emit(islands[index], settings, viewer, field);
    }
}

} // namespace sokoban
