#pragma once

#include "engine/LevelBackground.hpp"
#include "engine/Math.hpp"
#include "engine/Puzzle.hpp"
#include "engine/render/BackgroundIslands.hpp"
#include "engine/render/RenderTypes.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class AssetManifest;
struct IsoRenderLayout;

// Where the islands under a Floating level stand is decided once, when the
// level is saved, and stored in the level (`@islands`). The game only draws
// what it finds there.
//
// The islands hang dozens of tiles below a board that fills most of the
// picture, so a place chosen blind is usually behind the board. The bake
// first draws a map of what the level's own geometry covers of its camera's
// picture, and then keeps, of many places an island could stand, those from
// which enough of an island shows past the terrain.

// What a level's geometry covers of the picture its camera takes: a grid
// over the picture, each cell covered or open. It is the depth buffer's
// silhouette, worked out on the CPU from the boxes the frame's tiles stand
// in, its water and its authored faces.
class TerrainCoverMap {
public:
    TerrainCoverMap() = default;
    TerrainCoverMap(uint32_t width, uint32_t height);

    [[nodiscard]] uint32_t width() const { return width_; }
    [[nodiscard]] uint32_t height() const { return height_; }
    [[nodiscard]] bool cellCovered(uint32_t x, uint32_t y) const
    {
        return cells_[static_cast<std::size_t>(y) * width_ + x] != 0;
    }
    // Whether the picture shows the level at a place given in clip space, x
    // and y from -1 to 1. A place outside the picture shows nothing, which
    // is the same to an island as being covered.
    [[nodiscard]] bool covered(Vec2 clip) const;
    // Covers the convex outline of points given in clip space.
    void cover(std::span<const Vec2> clip);
    // The share of the picture the level covers.
    [[nodiscard]] float coveredShare() const;

private:
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    std::vector<uint8_t> cells_;
};

struct BackgroundIslandBakeSettings {
    // The picture the level is judged in. Islands that show at this shape
    // show on anything wider.
    Vec2 pictureExtent { 1920.0f, 1080.0f };
    uint32_t mapWidth = 192;
    uint32_t mapHeight = 108;
    // How much of an island must show past the terrain for it to be kept.
    float minimumVisibleShare = 0.4f;
    // The most islands kept in the nearer layer and in the far one. A
    // level gets fewer the less sky its picture has: `islandsPerOpenPicture`
    // to a layer for a picture that is all sky, and never fewer than one.
    uint32_t nearIslands = 2;
    uint32_t farIslands = 3;
    float islandsPerOpenPicture = 5.0f;
    // The spacing of the places tried in each layer, in tiles.
    float nearSpacing = 11.0f;
    float farSpacing = 15.0f;
    // No two kept islands overlap in the picture, whichever layers they are
    // in: this much of it at least is clear between the boxes they fill, as
    // a share of its height.
    float gap = 0.03f;
    // How much a place toward the picture's edge is preferred to one in
    // its middle, against the share of the island that shows there.
    float edgePreference = 0.3f;
};

// The camera a frame is drawn through, as the islands' code describes it.
[[nodiscard]] BackgroundIslandView backgroundIslandView(
    const IsoRenderLayout& layout, Vec2 renderExtent);

[[nodiscard]] TerrainCoverMap terrainCoverMap(
    const RenderFrameData& frame,
    const IsoRenderLayout& layout,
    Vec2 renderExtent,
    uint32_t width,
    uint32_t height);

// How much of an island shows in the picture past what `cover` covers, from
// none (0) to all of it (1).
[[nodiscard]] float backgroundIslandVisibleShare(
    const BackgroundIsland& island,
    const TerrainCoverMap& cover,
    const IsoRenderLayout& layout,
    Vec2 renderExtent);

// The upright box an island fills in the picture: its rim with the rocks
// and trees round it, its peak and its keel. In picture heights from the
// picture's middle, x growing rightward.
struct BackgroundIslandPictureBox {
    Vec2 minimum {};
    Vec2 maximum {};

    // Whether less than `gap` of the picture lies between the two.
    [[nodiscard]] bool within(const BackgroundIslandPictureBox& other, float gap) const
    {
        return minimum.x < other.maximum.x + gap && other.minimum.x < maximum.x + gap &&
            minimum.y < other.maximum.y + gap && other.minimum.y < maximum.y + gap;
    }
};

// Nothing for an island any part of which is behind the camera.
[[nodiscard]] std::optional<BackgroundIslandPictureBox> backgroundIslandPictureBox(
    const BackgroundIsland& island, const IsoRenderLayout& layout, Vec2 renderExtent);

// The islands for the level `frame` shows as it opens. The same frame and
// seed always give the same islands, and a different seed tries different
// places. No two of them overlap in the picture. A frame that draws no sky
// gets none.
[[nodiscard]] std::vector<BackgroundIsland> bakeBackgroundIslands(
    const RenderFrameData& frame,
    uint32_t seed,
    const BackgroundIslandBakeSettings& settings = {});

// The same for a level as it is stored, through the frame it opens on.
// Nothing when the level cannot be loaded.
[[nodiscard]] std::optional<std::vector<BackgroundIsland>> bakeBackgroundIslands(
    const Puzzle::Definition& definition,
    const AssetManifest& manifest,
    uint32_t seed,
    const BackgroundIslandBakeSettings& settings = {});

// A seed from a name, for a level that has a name and no seed yet. Never
// zero, which a level uses for "none chosen".
[[nodiscard]] uint32_t backgroundIslandSeedFromName(std::string_view name);

// Bakes `definition` in place: a Floating level gets its islands under the
// seed it already has, or under `fallbackSeed` if it has none, and a
// Grounded one loses them. Returns whether the level could be baked.
bool bakeBackgroundIslandsInto(
    Puzzle::Definition& definition,
    const AssetManifest& manifest,
    uint32_t fallbackSeed,
    const BackgroundIslandBakeSettings& settings = {});

struct BackgroundIslandBakeReport {
    // Puzzle files looked at, files whose text changed, and the islands
    // placed in all of them.
    uint32_t puzzles = 0;
    uint32_t written = 0;
    uint32_t islands = 0;
    // One line for each file that could not be read, baked or written.
    std::vector<std::string> failures;
};

// Bakes every puzzle of a campaign where it lies: each `puzzles/*.scr`
// under `campaignRoot` gets its islands, under the seed it has or one from
// its file name, and is rewritten if that changed its text. This is how the
// shipped puzzles are baked (`sokoban --bake-background-islands`). The
// overworld's screens are left alone: the overworld has no bake.
[[nodiscard]] BackgroundIslandBakeReport bakeCampaignBackgroundIslands(
    const std::filesystem::path& campaignRoot,
    const AssetManifest& manifest,
    const BackgroundIslandBakeSettings& settings = {});

} // namespace sokoban
