#include "engine/render/BackgroundIslandBake.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/AtomicFile.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/Rules.hpp"
#include "engine/render/IsoScenePreparer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace sokoban {
namespace {

constexpr float twoPi = 6.28318530718f;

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

// The two layers' own numbers in a seed, so their places differ.
constexpr std::array<uint32_t, backgroundIslandLayers.size()> layerSalts {
    0x6a09e667U, 0xbb67ae85U,
};

// Steps a value to a fraction a level file writes exactly and briefly.
float stepped(float value, float stepsPerUnit)
{
    return std::round(value * stepsPerUnit) / stepsPerUnit;
}

Vec4 clipFrom(const Mat4& clipFromWorld, Vec3 point)
{
    Vec4 clip {};
    const std::array<float, 4> world { point.x, point.y, point.z, 1.0f };
    std::array<float, 4> result {};
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t column = 0; column < 4; ++column) {
            result[row] += clipFromWorld.values[column * 4 + row] * world[column];
        }
    }
    clip = { result[0], result[1], result[2], result[3] };
    return clip;
}

// A point's place in the picture, or nothing for a point behind the camera.
std::optional<Vec2> pictureFrom(const Mat4& clipFromWorld, Vec3 point)
{
    const Vec4 clip = clipFrom(clipFromWorld, point);
    if (clip.w <= 1.0e-4f) {
        return std::nullopt;
    }
    return Vec2 { clip.x / clip.w, clip.y / clip.w };
}

float crossOf(Vec2 origin, Vec2 a, Vec2 b)
{
    return (a.x - origin.x) * (b.y - origin.y) - (a.y - origin.y) * (b.x - origin.x);
}

// The points an island is judged by: its rim's disc, which is what shows
// from above, and a ring partway up its peak.
constexpr std::size_t islandSampleCount = 21;
std::array<Vec3, islandSampleCount> islandSamples(const BackgroundIsland& island)
{
    const BackgroundIslandExtent extent = backgroundIslandExtent(island.kind);
    const float radius = extent.radius * island.scale;
    std::array<Vec3, islandSampleCount> samples {};
    std::size_t count = 0;
    samples[count++] = island.position;
    const auto ring = [&](std::size_t points, float reach, float lift, float turn) {
        for (std::size_t index = 0; index < points; ++index) {
            const float angle = turn + twoPi * static_cast<float>(index) / static_cast<float>(points);
            samples[count++] = island.position + Vec3 {
                std::cos(angle) * reach, std::sin(angle) * reach, lift,
            };
        }
    };
    ring(6, radius * 0.5f, 0.0f, 0.0f);
    ring(10, radius * 0.9f, 0.0f, 0.3f);
    ring(4, radius * 0.35f, extent.peak * island.scale * 0.5f, 0.7f);
    return samples;
}

float visibleShare(
    const BackgroundIsland& island, const TerrainCoverMap& cover, const Mat4& clipFromWorld)
{
    uint32_t showing = 0;
    for (const Vec3 sample : islandSamples(island)) {
        const std::optional<Vec2> place = pictureFrom(clipFromWorld, sample);
        if (place && !cover.covered(*place)) {
            ++showing;
        }
    }
    return static_cast<float>(showing) / static_cast<float>(islandSampleCount);
}

// The box round everything an island shows: rings at its rim, where its
// loose rocks and the trees that lean off it reach past the stone, at the
// height of the canopies, round its peak, and round its keel and the roots
// that hang beside it.
std::optional<BackgroundIslandPictureBox> pictureBox(
    const BackgroundIsland& island, const Mat4& clipFromWorld, float aspect)
{
    const BackgroundIslandExtent extent = backgroundIslandExtent(island.kind);
    const float radius = extent.radius * island.scale;
    BackgroundIslandPictureBox box {
        { std::numeric_limits<float>::max(), std::numeric_limits<float>::max() },
        { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() },
    };
    bool whole = true;
    const auto ring = [&](float reach, float lift) {
        constexpr std::size_t points = 8;
        for (std::size_t index = 0; index < points; ++index) {
            const float angle = twoPi * static_cast<float>(index) / static_cast<float>(points);
            const std::optional<Vec2> clip = pictureFrom(clipFromWorld, island.position + Vec3 {
                std::cos(angle) * reach, std::sin(angle) * reach, lift,
            });
            if (!clip) {
                whole = false;
                return;
            }
            const Vec2 place { clip->x * aspect * 0.5f, clip->y * 0.5f };
            box.minimum = { std::min(box.minimum.x, place.x), std::min(box.minimum.y, place.y) };
            box.maximum = { std::max(box.maximum.x, place.x), std::max(box.maximum.y, place.y) };
        }
    };
    ring(radius * 1.2f, 0.0f);
    ring(radius * 1.1f, 3.0f * island.scale);
    ring(radius * 0.45f, (extent.peak + 1.0f) * island.scale);
    ring(radius * 1.05f, -0.6f * extent.keelDepth * island.scale);
    ring(radius * 0.6f, -1.1f * extent.keelDepth * island.scale);
    if (!whole) {
        return std::nullopt;
    }
    return box;
}

struct Candidate {
    BackgroundIsland island;
    BackgroundIslandPictureBox box;
    float share = 0.0f;
    float rank = 0.0f;
};

} // namespace

TerrainCoverMap::TerrainCoverMap(uint32_t width, uint32_t height)
    : width_(width)
    , height_(height)
    , cells_(static_cast<std::size_t>(width) * height, uint8_t { 0 })
{
}

bool TerrainCoverMap::covered(Vec2 clip) const
{
    if (width_ == 0 || height_ == 0 ||
        !(clip.x >= -1.0f && clip.x < 1.0f && clip.y >= -1.0f && clip.y < 1.0f)) {
        return true;
    }
    const auto x = std::min(static_cast<uint32_t>((clip.x * 0.5f + 0.5f) * static_cast<float>(width_)), width_ - 1);
    const auto y = std::min(static_cast<uint32_t>((0.5f - clip.y * 0.5f) * static_cast<float>(height_)), height_ - 1);
    return cellCovered(x, y);
}

void TerrainCoverMap::cover(std::span<const Vec2> clip)
{
    if (width_ == 0 || height_ == 0 || clip.size() < 3 || clip.size() > 16) {
        return;
    }
    // The outline of the points, counter-clockwise, in cells.
    std::array<Vec2, 16> points {};
    for (std::size_t index = 0; index < clip.size(); ++index) {
        points[index] = {
            (clip[index].x * 0.5f + 0.5f) * static_cast<float>(width_),
            (0.5f - clip[index].y * 0.5f) * static_cast<float>(height_),
        };
    }
    std::sort(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(clip.size()),
        [](Vec2 a, Vec2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::array<Vec2, 34> hull {};
    std::size_t size = 0;
    for (std::size_t index = 0; index < clip.size(); ++index) {
        while (size >= 2 && crossOf(hull[size - 2], hull[size - 1], points[index]) <= 0.0f) --size;
        hull[size++] = points[index];
    }
    const std::size_t lower = size + 1;
    for (std::size_t index = clip.size() - 1; index-- > 0;) {
        while (size >= lower && crossOf(hull[size - 2], hull[size - 1], points[index]) <= 0.0f) --size;
        hull[size++] = points[index];
    }
    --size;
    if (size < 3) {
        return;
    }

    float top = hull[0].y;
    float bottom = hull[0].y;
    for (std::size_t index = 1; index < size; ++index) {
        top = std::min(top, hull[index].y);
        bottom = std::max(bottom, hull[index].y);
    }
    // A cell is covered when its middle is inside the outline. Boxes that
    // share a face share an edge here, and a middle on that edge belongs to
    // both, so neighbouring tiles leave no seam between them.
    const float slack = 1.0e-3f;
    const auto firstRow = static_cast<int64_t>(std::floor(top - 0.5f - slack)) + 1;
    const auto lastRow = static_cast<int64_t>(std::floor(bottom - 0.5f + slack));
    for (int64_t row = std::max<int64_t>(firstRow, 0);
         row <= std::min<int64_t>(lastRow, static_cast<int64_t>(height_) - 1); ++row) {
        const float y = static_cast<float>(row) + 0.5f;
        float left = static_cast<float>(width_);
        float right = 0.0f;
        bool crossed = false;
        for (std::size_t index = 0; index < size; ++index) {
            const Vec2 a = hull[index];
            const Vec2 b = hull[(index + 1) % size];
            if ((a.y < y - slack && b.y < y - slack) || (a.y > y + slack && b.y > y + slack)) {
                continue;
            }
            const float rise = b.y - a.y;
            if (std::abs(rise) < 1.0e-6f) {
                left = std::min({ left, a.x, b.x });
                right = std::max({ right, a.x, b.x });
            } else {
                const float along = std::clamp((y - a.y) / rise, 0.0f, 1.0f);
                const float x = a.x + (b.x - a.x) * along;
                left = std::min(left, x);
                right = std::max(right, x);
            }
            crossed = true;
        }
        if (!crossed) {
            continue;
        }
        const auto firstColumn = static_cast<int64_t>(std::floor(left - 0.5f - slack)) + 1;
        const auto lastColumn = static_cast<int64_t>(std::floor(right - 0.5f + slack));
        for (int64_t column = std::max<int64_t>(firstColumn, 0);
             column <= std::min<int64_t>(lastColumn, static_cast<int64_t>(width_) - 1); ++column) {
            cells_[static_cast<std::size_t>(row) * width_ + static_cast<std::size_t>(column)] = 1;
        }
    }
}

float TerrainCoverMap::coveredShare() const
{
    // A map of no size shows nothing, as `covered` has it.
    if (cells_.empty()) {
        return 1.0f;
    }
    return static_cast<float>(std::count(cells_.begin(), cells_.end(), uint8_t { 1 })) /
        static_cast<float>(cells_.size());
}

BackgroundIslandView backgroundIslandView(const IsoRenderLayout& layout, Vec2 renderExtent)
{
    // The corners of the view the sky's own rays leave through.
    const Mat4 worldFromClip = inverse(isoClipFromWorld(layout, renderExtent));
    BackgroundIslandView view { .eye = layout.cameraPosition };
    constexpr std::array<Vec2, 4> corners {
        Vec2 { -1.0f, -1.0f }, Vec2 { 1.0f, -1.0f },
        Vec2 { 1.0f, 1.0f }, Vec2 { -1.0f, 1.0f },
    };
    for (std::size_t index = 0; index < corners.size(); ++index) {
        const std::array<float, 4> clip { corners[index].x, corners[index].y, 0.999f, 1.0f };
        std::array<float, 4> world {};
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t column = 0; column < 4; ++column) {
                world[row] += worldFromClip.values[column * 4 + row] * clip[column];
            }
        }
        const float inverseW = std::abs(world[3]) > 1.0e-6f ? 1.0f / world[3] : 1.0f;
        view.cornerRays[index] = normalizeOr(
            Vec3 { world[0] * inverseW, world[1] * inverseW, world[2] * inverseW } - view.eye,
            Vec3 { 0.0f, 0.0f, -1.0f });
    }
    return view;
}

TerrainCoverMap terrainCoverMap(
    const RenderFrameData& frame,
    const IsoRenderLayout& layout,
    Vec2 renderExtent,
    uint32_t width,
    uint32_t height)
{
    TerrainCoverMap cover(width, height);
    const Mat4 clipFromWorld = isoClipFromWorld(layout, renderExtent);
    std::array<Vec2, 8> outline {};
    const auto coverPoints = [&](std::span<const Vec3> points) {
        std::size_t count = 0;
        for (const Vec3 point : points) {
            const std::optional<Vec2> place = pictureFrom(clipFromWorld, point);
            if (!place) {
                return;
            }
            outline[count++] = *place;
        }
        cover.cover({ outline.data(), count });
    };
    for (const RenderFrameData::Tile& tile : frame.tiles) {
        // What is drawn of the level itself: not the editor's previews, and
        // not a volume that is only there to be picked or outlined.
        if (tile.isEditorPreview || tile.isResizePreview || tile.pickOnly ||
            tile.interactionOutlineOnly) {
            continue;
        }
        coverPoints(isoTileCorners(tile));
    }
    for (const RenderFrameData::WaterSurface& water : frame.waterSurfaces) {
        if (water.isEditorPreview || water.isResizePreview) {
            continue;
        }
        const std::array<Vec3, 4> corners {
            Vec3 { water.position.x, water.position.y, water.elevation },
            Vec3 { water.position.x + water.size.x, water.position.y, water.elevation },
            Vec3 { water.position.x + water.size.x, water.position.y + water.size.y, water.elevation },
            Vec3 { water.position.x, water.position.y + water.size.y, water.elevation },
        };
        coverPoints(corners);
    }
    for (const RenderFrameData::IsoFace& face : frame.isoFaces) {
        if (face.translucent || face.isResizePreview) {
            continue;
        }
        coverPoints(face.vertices);
    }
    return cover;
}

float backgroundIslandVisibleShare(
    const BackgroundIsland& island,
    const TerrainCoverMap& cover,
    const IsoRenderLayout& layout,
    Vec2 renderExtent)
{
    return visibleShare(island, cover, isoClipFromWorld(layout, renderExtent));
}

std::optional<BackgroundIslandPictureBox> backgroundIslandPictureBox(
    const BackgroundIsland& island, const IsoRenderLayout& layout, Vec2 renderExtent)
{
    return pictureBox(island, isoClipFromWorld(layout, renderExtent),
        std::max(renderExtent.x, 1.0f) / std::max(renderExtent.y, 1.0f));
}

std::vector<BackgroundIsland> bakeBackgroundIslands(
    const RenderFrameData& frame,
    uint32_t seed,
    const BackgroundIslandBakeSettings& settings)
{
    std::vector<BackgroundIsland> islands;
    if (!frame.skyCloudsEnabled || frame.viewMode != RenderViewMode::Isometric3D ||
        frame.boardWidth == 0 || frame.boardHeight == 0 || backgroundIslandKindCount() == 0) {
        return islands;
    }
    const Vec2 extent = settings.pictureExtent;
    const IsoRenderLayout layout = isoRenderLayout(frame, extent);
    const TerrainCoverMap cover = terrainCoverMap(
        frame, layout, extent, settings.mapWidth, settings.mapHeight);
    const Mat4 clipFromWorld = isoClipFromWorld(layout, extent);
    const float aspect = std::max(extent.x, 1.0f) / std::max(extent.y, 1.0f);
    const auto place = [&](Vec3 point) -> std::optional<Vec2> {
        const std::optional<Vec2> clip = pictureFrom(clipFromWorld, point);
        if (!clip) {
            return std::nullopt;
        }
        return Vec2 { clip->x * aspect * 0.5f, clip->y * 0.5f };
    };

    std::array<BackgroundIslandPictureBox, backgroundIslandBakeCapacity> kept {};
    std::size_t keptCount = 0;
    std::vector<Candidate> candidates;
    for (std::size_t layerIndex = 0; layerIndex < backgroundIslandLayers.size(); ++layerIndex) {
        const BackgroundIslandLayer& layer = backgroundIslandLayers[layerIndex];
        const uint32_t budget = std::min(
            layer.farCopies ? settings.farIslands : settings.nearIslands,
            std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(
                (1.0f - cover.coveredShare()) * settings.islandsPerOpenPicture))));
        const float spacing = std::max(layer.farCopies ? settings.farSpacing : settings.nearSpacing, 1.0f);
        const std::optional<FramedBoardArea> area = visiblePlaneArea(
            layout, extent, (layer.top + layer.bottom) * 0.5f);
        if (budget == 0 || !area) {
            continue;
        }
        const auto firstX = static_cast<int64_t>(std::floor(area->minimum.x / spacing)) - 1;
        const auto lastX = static_cast<int64_t>(std::floor(area->maximum.x / spacing)) + 1;
        const auto firstY = static_cast<int64_t>(std::floor(area->minimum.y / spacing)) - 1;
        const auto lastY = static_cast<int64_t>(std::floor(area->maximum.y / spacing)) + 1;
        // A camera that looks almost along the layer sees more of it than
        // is worth searching.
        if (lastX - firstX > 96 || lastY - firstY > 96) {
            continue;
        }
        candidates.clear();
        for (int64_t y = firstY; y <= lastY; ++y) {
            for (int64_t x = firstX; x <= lastX; ++x) {
                const uint32_t key = mix(mix(seed ^ layerSalts[layerIndex]) ^
                    (static_cast<uint32_t>(x) * 0x8da6b343U) ^ (static_cast<uint32_t>(y) * 0xd8163841U));
                Random random(key);
                Candidate candidate;
                BackgroundIsland& island = candidate.island;
                island.position = {
                    stepped((static_cast<float>(x) + random.between(0.15f, 0.85f)) * spacing, 16.0f),
                    stepped((static_cast<float>(y) + random.between(0.15f, 0.85f)) * spacing, 16.0f),
                    stepped(random.between(layer.bottom, layer.top), 16.0f),
                };
                island.kind = static_cast<uint8_t>(std::min<std::size_t>(
                    static_cast<std::size_t>(random.next() * static_cast<float>(backgroundIslandKindCount())),
                    backgroundIslandKindCount() - 1));
                island.yawDegrees = std::floor(random.next() * 360.0f);
                island.scale = stepped(random.between(layer.smallest, layer.largest), 64.0f);
                island.farCopy = layer.farCopies;
                island.key = mix(key ^ 0x3c6ef372U);
                const float preference = random.next();
                const std::optional<Vec2> middle = place(island.position);
                const std::optional<BackgroundIslandPictureBox> box =
                    pictureBox(island, clipFromWorld, aspect);
                if (!middle || !box) {
                    continue;
                }
                candidate.box = *box;
                candidate.share = visibleShare(island, cover, clipFromWorld);
                if (candidate.share < settings.minimumVisibleShare) {
                    continue;
                }
                // More of an island showing is better, but not so much
                // better that every level takes the same open corner. The
                // middle of the picture is where the puzzle is played, so
                // an island would sooner stand toward its edge.
                const float outward = std::min(
                    std::sqrt(middle->x * middle->x + middle->y * middle->y) / 0.6f, 1.0f);
                candidate.rank = candidate.share + 0.35f * preference +
                    settings.edgePreference * outward;
                candidates.push_back(candidate);
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(),
            [](const Candidate& a, const Candidate& b) { return a.rank > b.rank; });
        uint32_t taken = 0;
        for (const Candidate& candidate : candidates) {
            if (taken >= budget || keptCount >= kept.size()) {
                break;
            }
            // The best place first, and then only places whose island
            // would overlap none already kept: not one beside it in its
            // own layer, and not one in front of it or behind.
            const bool crowded = std::any_of(kept.begin(), kept.begin() + keptCount,
                [&](const BackgroundIslandPictureBox& other) {
                    return candidate.box.within(other, settings.gap);
                });
            if (crowded) {
                continue;
            }
            kept[keptCount++] = candidate.box;
            islands.push_back(candidate.island);
            ++taken;
        }
    }
    return islands;
}

std::optional<std::vector<BackgroundIsland>> bakeBackgroundIslands(
    const Puzzle::Definition& definition,
    const AssetManifest& manifest,
    uint32_t seed,
    const BackgroundIslandBakeSettings& bakeSettings)
{
    try {
        const Puzzle puzzle = Puzzle::loadFromDefinition(definition, "background island bake");
        if (puzzle.levelType() != LevelType::Floating) {
            return std::vector<BackgroundIsland> {};
        }
        // The frame the level opens on: the same tiles and the same camera
        // the game will draw it with.
        const GameState state = rules::initialState(puzzle);
        GameplayPresentation presentation;
        presentation.resetEntities(state);
        PresentationSettings settings;
        settings.applyTileScales(manifest);
        settings.geometry.processGroundGeometry = false;
        const RenderFrameData frame = RenderFrameBuilder::buildGameplay({
            .manifest = manifest,
            .puzzle = puzzle,
            .state = state,
            .projectedState = state,
            .presentation = presentation,
            .settings = settings,
        });
        return bakeBackgroundIslands(frame, seed, bakeSettings);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

uint32_t backgroundIslandSeedFromName(std::string_view name)
{
    // FNV-1a, then stirred: names that differ in their last digit should
    // not give neighbouring seeds.
    uint32_t hash = 2166136261U;
    for (const char character : name) {
        hash ^= static_cast<uint8_t>(character);
        hash *= 16777619U;
    }
    hash = mix(hash);
    return hash != 0 ? hash : 1U;
}

bool bakeBackgroundIslandsInto(
    Puzzle::Definition& definition,
    const AssetManifest& manifest,
    uint32_t fallbackSeed,
    const BackgroundIslandBakeSettings& settings)
{
    if (definition.levelType != LevelType::Floating) {
        definition.backgroundIslands.islands.reset();
        return true;
    }
    if (definition.backgroundIslands.seed == 0) {
        definition.backgroundIslands.seed = fallbackSeed != 0 ? fallbackSeed : 1U;
    }
    // Baked as if it had none: an island's place never depends on where
    // the last bake put it.
    std::optional<std::vector<BackgroundIsland>> baked = bakeBackgroundIslands(
        definition, manifest, definition.backgroundIslands.seed, settings);
    if (!baked) {
        return false;
    }
    definition.backgroundIslands.islands = std::move(baked);
    return true;
}

BackgroundIslandBakeReport bakeCampaignBackgroundIslands(
    const std::filesystem::path& campaignRoot,
    const AssetManifest& manifest,
    const BackgroundIslandBakeSettings& settings)
{
    BackgroundIslandBakeReport report;
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(campaignRoot / "puzzles", error), end;
         !error && entry != end; entry.increment(error)) {
        if (entry->path().extension() == ".scr") {
            files.push_back(entry->path());
        }
    }
    if (error) {
        report.failures.push_back(
            (campaignRoot / "puzzles").string() + ": " + error.message());
        return report;
    }
    std::sort(files.begin(), files.end());
    for (const std::filesystem::path& file : files) {
        ++report.puzzles;
        try {
            std::ifstream input(file, std::ios::binary);
            std::stringstream current;
            current << input.rdbuf();
            if (!input) {
                throw std::runtime_error("cannot read the file");
            }
            // Windows refuses to replace a file that is still open.
            input.close();
            Puzzle::Definition definition = Puzzle::loadDefinitionFromFile(file);
            if (!bakeBackgroundIslandsInto(definition, manifest,
                    backgroundIslandSeedFromName(file.stem().string()), settings)) {
                throw std::runtime_error("the puzzle does not load");
            }
            if (definition.backgroundIslands.islands) {
                report.islands += static_cast<uint32_t>(definition.backgroundIslands.islands->size());
            }
            std::string text;
            for (const std::string& line : Puzzle::serializeDefinition(definition)) {
                text += line;
                text += '\n';
            }
            if (text != current.str()) {
                atomicFile::write(file, text);
                ++report.written;
            }
        } catch (const std::exception& exception) {
            report.failures.push_back(file.string() + ": " + exception.what());
        }
    }
    return report;
}

} // namespace sokoban
