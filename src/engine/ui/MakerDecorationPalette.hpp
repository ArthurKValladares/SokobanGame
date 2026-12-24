#pragma once

#include "engine/Math.hpp"
#include "engine/TileDecorations.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

// How the Maker's palette shows and finds each style of tile decoration.
namespace sokoban::makerDecorationPalette {

// Part of a thumbnail, in its 28 by 28 square.
struct Shape {
    Vec2 position;
    Vec2 size;
    Vec4 color;
    float radius;
};

struct Entry {
    using Shapes = std::array<Shape, 12>;

    TileDecorations::Style style;
    // Marks the style's options and layouts.
    Vec4 color;
    // More words to find it by.
    std::string_view aliases;
    // The first shapes are the thumbnail. The rest are empty.
    Shapes shapes;

    [[nodiscard]] constexpr std::span<const Shape> thumbnail() const
    {
        std::size_t count = 0;
        while (count < shapes.size() && shapes[count].size.x > 0.0f) ++count;
        return { shapes.data(), count };
    }
};

namespace colors {
inline constexpr Vec4 olive { 0.56f, 0.55f, 0.20f, 1.0f };
inline constexpr Vec4 gold { 0.80f, 0.62f, 0.22f, 1.0f };
inline constexpr Vec4 green { 0.27f, 0.62f, 0.33f, 1.0f };
inline constexpr Vec4 lime { 0.55f, 0.78f, 0.30f, 1.0f };
inline constexpr Vec4 teal { 0.16f, 0.60f, 0.58f, 1.0f };
inline constexpr Vec4 bark { 0.45f, 0.31f, 0.20f, 1.0f };
inline constexpr Vec4 pale { 0.80f, 0.66f, 0.47f, 1.0f };
inline constexpr Vec4 moss { 0.38f, 0.62f, 0.20f, 1.0f };
inline constexpr Vec4 grey { 0.62f, 0.66f, 0.70f, 1.0f };
inline constexpr Vec4 warm { 0.74f, 0.67f, 0.57f, 1.0f };
inline constexpr Vec4 blue { 0.45f, 0.58f, 0.76f, 1.0f };
inline constexpr Vec4 red { 0.90f, 0.33f, 0.28f, 1.0f };
inline constexpr Vec4 orange { 0.97f, 0.58f, 0.22f, 1.0f };
inline constexpr Vec4 yellow { 0.86f, 0.76f, 0.24f, 1.0f };
inline constexpr Vec4 violet { 0.60f, 0.38f, 0.82f, 1.0f };
inline constexpr Vec4 ink { 0.28f, 0.20f, 0.46f, 1.0f };
inline constexpr Vec4 shell { 0.93f, 0.91f, 0.86f, 1.0f };
inline constexpr Vec4 plank { 0.56f, 0.35f, 0.20f, 1.0f };
inline constexpr Vec4 brass { 0.88f, 0.68f, 0.24f, 1.0f };
inline constexpr Vec4 ice { 0.62f, 0.85f, 0.97f, 1.0f };
inline constexpr Vec4 deep { 0.33f, 0.62f, 0.88f, 1.0f };
inline constexpr Vec4 clay { 0.78f, 0.42f, 0.26f, 1.0f };
inline constexpr Vec4 glaze { 0.24f, 0.72f, 0.76f, 1.0f };
inline constexpr Vec4 rim { 0.95f, 0.80f, 0.55f, 1.0f };
inline constexpr Vec4 pool { 0.12f, 0.68f, 0.68f, 1.0f };
inline constexpr Vec4 lava { 0.30f, 0.25f, 0.30f, 1.0f };
inline constexpr Vec4 glow { 1.00f, 0.56f, 0.14f, 1.0f };
inline constexpr Vec4 tube { 0.88f, 0.86f, 0.80f, 1.0f };
inline constexpr Vec4 marble { 0.88f, 0.88f, 0.84f, 1.0f };
inline constexpr Vec4 shade { 0.66f, 0.68f, 0.67f, 1.0f };
inline constexpr Vec4 wood { 0.65f, 0.44f, 0.24f, 1.0f };
inline constexpr Vec4 rail { 0.55f, 0.41f, 0.27f, 1.0f };
inline constexpr Vec4 railPost { 0.42f, 0.30f, 0.20f, 1.0f };
inline constexpr Vec4 bollard { 0.55f, 0.49f, 0.41f, 1.0f };
inline constexpr Vec4 hemp { 0.86f, 0.71f, 0.46f, 1.0f };
inline constexpr Vec4 stake { 0.40f, 0.30f, 0.20f, 1.0f };
inline constexpr Vec4 willow { 0.72f, 0.58f, 0.38f, 1.0f };
inline constexpr Vec4 greyWillow { 0.62f, 0.55f, 0.43f, 1.0f };
inline constexpr Vec4 iron { 0.30f, 0.31f, 0.35f, 1.0f };
inline constexpr Vec4 snowPost { 0.58f, 0.49f, 0.39f, 1.0f };
inline constexpr Vec4 snowSlat { 0.80f, 0.36f, 0.22f, 1.0f };
inline constexpr Vec4 snow { 0.93f, 0.95f, 0.99f, 1.0f };
inline constexpr Vec4 blade { 0.40f, 0.69f, 0.25f, 1.0f };
inline constexpr Vec4 pebble { 0.64f, 0.67f, 0.61f, 1.0f };
inline constexpr Vec4 cushion { 0.46f, 0.60f, 0.22f, 1.0f };
inline constexpr Vec4 leaf { 0.83f, 0.46f, 0.18f, 1.0f };
} // namespace colors

// Small pieces strewn over the ground.
[[nodiscard]] constexpr Entry::Shapes strewn(Vec4 color)
{
    return {{ { { 4, 18 }, { 8, 6 }, color, 3 },
              { { 13, 16 }, { 7, 5 }, color, 2.5f },
              { { 18, 21 }, { 6, 4 }, color, 2 },
              { { 6, 10 }, { 6, 4 }, color, 2 } }};
}

// One of the six beads of a rope that sags between its posts.
[[nodiscard]] constexpr Shape ropeBead(int index)
{
    const float t = static_cast<float>(index) / 5.0f;
    return { { 7.0f + 12.0f * t, 9.5f + 9.0f * t * (1.0f - t) },
             { 3, 2.5f }, colors::hemp, 1.25f };
}

inline constexpr std::array entries {
    Entry { TileDecorations::Style::Pebbles, { 0.72f, 0.76f, 0.72f, 1.0f }, "foliage surface details",
        strewn(colors::pebble) },
    Entry { TileDecorations::Style::Grass, { 0.40f, 0.78f, 0.32f, 1.0f }, "foliage surface details",
        {{ { { 5, 15 }, { 2.5f, 10 }, colors::blade, 1 },
           { { 9, 9 }, { 2.5f, 16 }, colors::blade, 1 },
           { { 13, 13 }, { 2.5f, 12 }, colors::blade, 1 },
           { { 17, 6 }, { 2.5f, 19 }, colors::blade, 1 },
           { { 21, 12 }, { 2.5f, 13 }, colors::blade, 1 } }} },
    Entry { TileDecorations::Style::Moss, { 0.61f, 0.73f, 0.27f, 1.0f }, "foliage surface details",
        strewn(colors::cushion) },
    Entry { TileDecorations::Style::Leaves, { 0.93f, 0.53f, 0.21f, 1.0f }, "leaves fallen autumn litter foliage",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Flowers, { 0.86f, 0.55f, 0.86f, 1.0f }, "flowers wildflowers meadow blossoms daisies foliage",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Hedge, { 0.18f, 0.46f, 0.20f, 1.0f }, "hedge box hedge topiary garden border shrub",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::SnowDrift, { 0.86f, 0.92f, 1.0f, 1.0f }, "snow drift winter bank ice wall foot",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::SnowCap, { 0.86f, 0.92f, 1.0f, 1.0f }, "snow cap winter frost wall top",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Reeds, { 0.55f, 0.66f, 0.30f, 1.0f }, "reeds cattails bulrush marsh pond water edge swamp",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::DryStone, { 0.72f, 0.69f, 0.61f, 1.0f }, "dry stone wall drystone field stones low wall border rustic",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::SandDrift, { 0.93f, 0.80f, 0.58f, 1.0f }, "sand drift ripples dune desert beach wall foot",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Ferns, { 0.42f, 0.66f, 0.24f, 1.0f }, "mushrooms ferns fungi toadstools forest woodland undergrowth foliage",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Shore, { 0.95f, 0.78f, 0.66f, 1.0f }, "shells driftwood beach seashells coast shore strand wood",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Scree, { 0.42f, 0.47f, 0.54f, 1.0f }, "scree slate shards rubble rocks talus mountain loose stones",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Tufts, { 0.86f, 0.72f, 0.42f, 1.0f }, "dry tufts twigs straw steppe savanna dead grass sticks autumn",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Pine, { 0.56f, 0.26f, 0.10f, 1.0f }, "pine needles cones conifer forest litter evergreen",
        strewn(colors::leaf) },
    Entry { TileDecorations::Style::Fence, { 0.79f, 0.58f, 0.33f, 1.0f }, "fences railing barrier wood",
        {{ { { 4, 5 }, { 4, 20 }, colors::wood, 1 },
           { { 20, 5 }, { 4, 20 }, colors::wood, 1 },
           { { 6, 10 }, { 16, 3 }, colors::wood, 1 },
           { { 6, 18 }, { 16, 3 }, colors::wood, 1 } }} },
    Entry { TileDecorations::Style::LogRail, { 0.62f, 0.45f, 0.29f, 1.0f }, "log rail fence split rail paddock farm forest posts timber",
        {{ { { 4, 4 }, { 5, 21 }, colors::railPost, 2.5f },
           { { 19, 4 }, { 5, 21 }, colors::railPost, 2.5f },
           { { 3, 9 }, { 22, 3.5f }, colors::rail, 1.75f },
           { { 3, 16 }, { 22, 3.5f }, colors::rail, 1.75f } }} },
    Entry { TileDecorations::Style::Rope, { 0.90f, 0.75f, 0.49f, 1.0f }, "rope and post fence cord bollards beach dock harbour pier",
        {{ { { 4, 6 }, { 4, 19 }, colors::bollard, 2 },
           { { 20, 6 }, { 4, 19 }, colors::bollard, 2 },
           ropeBead(0), ropeBead(1), ropeBead(2), ropeBead(3), ropeBead(4), ropeBead(5) }} },
    Entry { TileDecorations::Style::Wattle, { 0.76f, 0.62f, 0.40f, 1.0f }, "wattle fence woven willow hurdle wicker marsh garden",
        {{ { { 4, 8 }, { 20, 2.8f }, colors::willow, 1.4f },
           { { 4, 11.4f }, { 20, 2.8f }, colors::greyWillow, 1.4f },
           { { 4, 14.8f }, { 20, 2.8f }, colors::willow, 1.4f },
           { { 4, 18.2f }, { 20, 2.8f }, colors::greyWillow, 1.4f },
           { { 4, 21.6f }, { 20, 2.8f }, colors::willow, 1.4f },
           { { 4, 5 }, { 2.5f, 20 }, colors::stake, 1 },
           { { 11, 5 }, { 2.5f, 20 }, colors::stake, 1 },
           { { 17, 5 }, { 2.5f, 20 }, colors::stake, 1 },
           { { 22, 5 }, { 2.5f, 20 }, colors::stake, 1 } }} },
    Entry { TileDecorations::Style::IronRailing, { 0.52f, 0.55f, 0.62f, 1.0f }, "iron railing fence wrought metal spikes finials park town garden gate",
        {{ { { 3, 6 }, { 4, 19 }, colors::iron, 0.5f },
           { { 21, 6 }, { 4, 19 }, colors::iron, 0.5f },
           { { 3.5f, 3.5f }, { 3, 3 }, colors::iron, 1.5f },
           { { 21.5f, 3.5f }, { 3, 3 }, colors::iron, 1.5f },
           { { 6, 10 }, { 16, 1.5f }, colors::iron, 0.5f },
           { { 6, 21 }, { 16, 1.5f }, colors::iron, 0.5f },
           { { 9, 8 }, { 1.5f, 16 }, colors::iron, 0.5f },
           { { 8.25f, 6 }, { 3, 2.5f }, colors::iron, 1.25f },
           { { 13, 8 }, { 1.5f, 16 }, colors::iron, 0.5f },
           { { 12.25f, 6 }, { 3, 2.5f }, colors::iron, 1.25f },
           { { 17, 8 }, { 1.5f, 16 }, colors::iron, 0.5f },
           { { 16.25f, 6 }, { 3, 2.5f }, colors::iron, 1.25f } }} },
    Entry { TileDecorations::Style::SnowFence, { 0.84f, 0.40f, 0.26f, 1.0f }, "snow fence slat lath wire winter red drift",
        {{ { { 7, 6 }, { 2, 19 }, colors::snowSlat, 0.5f },
           { { 10, 6 }, { 2, 19 }, colors::snowSlat, 0.5f },
           { { 13, 6 }, { 2, 19 }, colors::snowSlat, 0.5f },
           { { 16, 6 }, { 2, 19 }, colors::snowSlat, 0.5f },
           { { 19, 6 }, { 2, 19 }, colors::snowSlat, 0.5f },
           { { 3, 5 }, { 4, 20 }, colors::snowPost, 1.5f },
           { { 21, 5 }, { 4, 20 }, colors::snowPost, 1.5f },
           { { 3, 21 }, { 22, 4 }, colors::snow, 2 },
           { { 2.5f, 3.5f }, { 5, 3 }, colors::snow, 1.5f },
           { { 20.5f, 3.5f }, { 5, 3 }, colors::snow, 1.5f } }} },
    // Whole-tile pieces for the bottom of water.
    Entry { TileDecorations::Style::Kelp, colors::olive, "kelp seaweed algae sea forest tall plant ocean",
        {{ { { 8, 4 }, { 2, 21 }, colors::olive, 1 },
           { { 18, 7 }, { 2, 18 }, colors::gold, 1 },
           { { 3, 8 }, { 6, 3 }, colors::olive, 1.5f },
           { { 9, 13 }, { 6, 3 }, colors::olive, 1.5f },
           { { 3, 18 }, { 6, 3 }, colors::olive, 1.5f },
           { { 13, 10 }, { 6, 3 }, colors::gold, 1.5f },
           { { 19, 15 }, { 6, 3 }, colors::gold, 1.5f } }} },
    Entry { TileDecorations::Style::RibbonWeed, colors::green, "ribbon weed eelgrass seagrass tape grass river lake plant foliage",
        {{ { { 4, 10 }, { 3, 15 }, colors::teal, 1.5f },
           { { 8, 5 }, { 3, 20 }, colors::green, 1.5f },
           { { 12, 9 }, { 3, 16 }, colors::lime, 1.5f },
           { { 16, 4 }, { 3, 21 }, colors::green, 1.5f },
           { { 20, 11 }, { 3, 14 }, colors::teal, 1.5f } }} },
    Entry { TileDecorations::Style::Pondweed, colors::lime, "pondweed milfoil hornwort feathery lake pond plant foliage",
        {{ { { 13, 4 }, { 2, 21 }, colors::red, 1 },
           { { 11, 4 }, { 6, 3 }, colors::lime, 1.5f },
           { { 9, 9 }, { 10, 3 }, colors::lime, 1.5f },
           { { 7, 14 }, { 14, 3 }, colors::green, 1.5f },
           { { 5, 19 }, { 18, 3 }, colors::green, 1.5f } }} },
    Entry { TileDecorations::Style::SunkenLog, colors::bark, "sunken log driftwood trunk timber wood lake forest swamp",
        {{ { { 3, 12 }, { 20, 9 }, colors::bark, 4 },
           { { 18, 12 }, { 7, 9 }, colors::pale, 3.5f },
           { { 20, 15 }, { 3, 3 }, colors::bark, 1.5f },
           { { 7, 9 }, { 8, 5 }, colors::moss, 2.5f } }} },
    Entry { TileDecorations::Style::DrownedRoots, colors::bark, "drowned roots stump tree wood swamp mangrove lake forest",
        {{ { { 9, 5 }, { 10, 12 }, colors::bark, 3 },
           { { 10, 4 }, { 8, 4 }, colors::pale, 2 },
           { { 4, 14 }, { 4, 11 }, colors::bark, 2 },
           { { 12, 15 }, { 4, 10 }, colors::bark, 2 },
           { { 20, 14 }, { 4, 11 }, colors::bark, 2 } }} },
    Entry { TileDecorations::Style::MossyBoulders, colors::grey, "mossy boulders rocks stones river lake moss",
        {{ { { 4, 8 }, { 14, 14 }, colors::grey, 6 },
           { { 15, 14 }, { 10, 9 }, colors::warm, 4.5f },
           { { 3, 18 }, { 7, 6 }, colors::blue, 3 },
           { { 7, 7 }, { 8, 5 }, colors::moss, 2.5f } }} },
    Entry { TileDecorations::Style::BranchCoral, colors::red, "branching coral staghorn reef sea tropical beach",
        {{ { { 12, 8 }, { 4, 17 }, colors::red, 2 },
           { { 6, 5 }, { 3, 10 }, colors::red, 1.5f },
           { { 6, 13 }, { 8, 3 }, colors::red, 1.5f },
           { { 20, 4 }, { 3, 12 }, colors::orange, 1.5f },
           { { 14, 14 }, { 9, 3 }, colors::orange, 1.5f } }} },
    Entry { TileDecorations::Style::BrainCoral, colors::yellow, "brain coral tube sponge reef sea tropical beach",
        {{ { { 3, 12 }, { 15, 12 }, colors::yellow, 6 },
           { { 6, 15 }, { 9, 2 }, colors::olive, 1 },
           { { 5, 19 }, { 11, 2 }, colors::olive, 1 },
           { { 18, 7 }, { 4, 17 }, colors::teal, 1.5f },
           { { 23, 11 }, { 3, 13 }, colors::teal, 1.5f } }} },
    Entry { TileDecorations::Style::SeaFan, colors::violet, "sea fans gorgonian coral reef sea tropical",
        {{ { { 4, 5 }, { 20, 13 }, colors::violet, 6.5f },
           { { 8, 8 }, { 2, 8 }, colors::ink, 1 },
           { { 13, 6 }, { 2, 18 }, colors::ink, 1 },
           { { 18, 8 }, { 2, 8 }, colors::ink, 1 },
           { { 10, 22 }, { 8, 3 }, colors::grey, 1.5f } }} },
    Entry { TileDecorations::Style::Starfish, colors::orange, "starfish sea star urchins beach sand sea",
        {{ { { 9, 3 }, { 3, 9 }, colors::orange, 1.5f },
           { { 3, 9 }, { 15, 4 }, colors::orange, 2 },
           { { 5, 12 }, { 4, 8 }, colors::orange, 2 },
           { { 12, 12 }, { 4, 8 }, colors::orange, 2 },
           { { 17, 16 }, { 8, 8 }, colors::ink, 4 } }} },
    Entry { TileDecorations::Style::GiantClam, colors::blue, "giant clams shell oyster reef sea pearl",
        {{ { { 3, 14 }, { 22, 9 }, colors::shell, 4 },
           { { 3, 10 }, { 22, 5 }, colors::shell, 2.5f },
           { { 5, 11 }, { 18, 5 }, colors::deep, 2.5f },
           { { 7, 12 }, { 14, 2 }, colors::ice, 1 } }} },
    Entry { TileDecorations::Style::TreasureChest, colors::brass, "treasure chest gold coins gems pirate shipwreck loot",
        {{ { { 4, 6 }, { 20, 8 }, colors::plank, 3 },
           { { 4, 14 }, { 20, 10 }, colors::plank, 1 },
           { { 4, 13 }, { 20, 2 }, colors::brass, 0 },
           { { 7, 6 }, { 2, 18 }, colors::brass, 0 },
           { { 19, 6 }, { 2, 18 }, colors::brass, 0 },
           { { 12, 12 }, { 4, 5 }, colors::brass, 1 } }} },
    Entry { TileDecorations::Style::IceShards, colors::ice, "ice shards crystals frozen winter snow glacier",
        {{ { { 11, 3 }, { 6, 21 }, colors::ice, 2 },
           { { 5, 10 }, { 5, 14 }, colors::deep, 2 },
           { { 18, 8 }, { 5, 16 }, colors::deep, 2 },
           { { 3, 22 }, { 22, 3 }, colors::shell, 1.5f } }} },
    Entry { TileDecorations::Style::SunkenJars, colors::clay, "sunken jars pots amphora vase pottery desert ruins",
        {{ { { 8, 10 }, { 13, 14 }, colors::clay, 5.5f },
           { { 11, 5 }, { 7, 6 }, colors::clay, 1 },
           { { 10, 4 }, { 9, 2 }, colors::pale, 1 },
           { { 8, 15 }, { 13, 2 }, colors::glaze, 0 } }} },
    Entry { TileDecorations::Style::MineralTerrace, colors::pool, "mineral terraces hot spring pools travertine geyser desert",
        {{ { { 3, 15 }, { 22, 9 }, colors::rim, 4 },
           { { 5, 16 }, { 18, 5 }, colors::pool, 2.5f },
           { { 8, 8 }, { 12, 8 }, colors::shell, 3.5f },
           { { 10, 9 }, { 8, 4 }, colors::pool, 2 } }} },
    Entry { TileDecorations::Style::LavaVent, colors::glow, "lava vents volcano hydrothermal black smoker volcanic magma",
        {{ { { 5, 14 }, { 18, 11 }, colors::lava, 3 },
           { { 8, 8 }, { 12, 9 }, colors::lava, 2 },
           { { 10, 5 }, { 8, 4 }, colors::glow, 1.5f },
           { { 12, 8 }, { 2, 10 }, colors::glow, 1 },
           { { 17, 8 }, { 2, 6 }, colors::glow, 1 } }} },
    Entry { TileDecorations::Style::TubeWorms, colors::red, "tube worms giant hydrothermal deep sea volcanic",
        {{ { { 5, 11 }, { 4, 14 }, colors::tube, 1.5f },
           { { 12, 7 }, { 4, 18 }, colors::tube, 1.5f },
           { { 19, 12 }, { 4, 13 }, colors::tube, 1.5f },
           { { 4, 6 }, { 6, 6 }, colors::red, 3 },
           { { 11, 2 }, { 6, 6 }, colors::red, 3 },
           { { 18, 7 }, { 6, 6 }, colors::red, 3 } }} },
    Entry { TileDecorations::Style::FallenColumn, colors::marble, "fallen columns pillar marble ruins temple ancient greek roman",
        {{ { { 4, 5 }, { 9, 19 }, colors::marble, 1 },
           { { 6, 6 }, { 1.5f, 17 }, colors::shade, 0 },
           { { 9.5f, 6 }, { 1.5f, 17 }, colors::shade, 0 },
           { { 12, 16 }, { 13, 8 }, colors::marble, 1 },
           { { 13, 18 }, { 11, 1.5f }, colors::shade, 0 },
           { { 13, 21 }, { 11, 1.5f }, colors::shade, 0 } }} },
};

// By style, so that the palette can ask for these in every row.
inline constexpr auto entryIndices = [] {
    std::array<uint8_t, entries.size()> indices {};
    for (std::size_t i = 0; i < entries.size(); ++i)
        indices[static_cast<std::size_t>(entries[i].style)] = static_cast<uint8_t>(i);
    return indices;
}();

[[nodiscard]] constexpr const Entry& entryFor(TileDecorations::Style style)
{
    return entries[entryIndices[static_cast<std::size_t>(style)]];
}
static_assert(entries.size() == TileDecorations::styles.size() &&
    [] {
        for (const auto style : TileDecorations::styles)
            if (entryFor(style).style != style) return false;
        return true;
    }(), "Every style of tile decoration needs an entry.");

} // namespace sokoban::makerDecorationPalette
