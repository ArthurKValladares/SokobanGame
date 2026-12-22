#pragma once

#include "engine/Math.hpp"
#include "engine/TileDecorations.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

// How the Maker's palette shows and finds the pieces for the bottom of water.
namespace sokoban::makerUnderwaterPalette {

// Part of a thumbnail, in its 28 by 28 square.
struct Shape {
    Vec2 position;
    Vec2 size;
    Vec4 color;
    float radius;
};

struct Entry {
    TileDecorations::Style style;
    Vec4 color;
    std::string_view aliases;
    std::array<Shape, 7> shapes;
    std::size_t shapeCount;

    [[nodiscard]] constexpr std::span<const Shape> thumbnail() const
    {
        return { shapes.data(), shapeCount };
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
} // namespace colors

inline constexpr std::array entries {
    Entry { TileDecorations::Style::Kelp, colors::olive, "kelp seaweed algae sea forest tall plant ocean",
        {{ { { 8, 4 }, { 2, 21 }, colors::olive, 1 },
           { { 18, 7 }, { 2, 18 }, colors::gold, 1 },
           { { 3, 8 }, { 6, 3 }, colors::olive, 1.5f },
           { { 9, 13 }, { 6, 3 }, colors::olive, 1.5f },
           { { 3, 18 }, { 6, 3 }, colors::olive, 1.5f },
           { { 13, 10 }, { 6, 3 }, colors::gold, 1.5f },
           { { 19, 15 }, { 6, 3 }, colors::gold, 1.5f } }}, 7 },
    Entry { TileDecorations::Style::RibbonWeed, colors::green, "ribbon weed eelgrass seagrass tape grass river lake plant foliage",
        {{ { { 4, 10 }, { 3, 15 }, colors::teal, 1.5f },
           { { 8, 5 }, { 3, 20 }, colors::green, 1.5f },
           { { 12, 9 }, { 3, 16 }, colors::lime, 1.5f },
           { { 16, 4 }, { 3, 21 }, colors::green, 1.5f },
           { { 20, 11 }, { 3, 14 }, colors::teal, 1.5f } }}, 5 },
    Entry { TileDecorations::Style::Pondweed, colors::lime, "pondweed milfoil hornwort feathery lake pond plant foliage",
        {{ { { 13, 4 }, { 2, 21 }, colors::red, 1 },
           { { 11, 4 }, { 6, 3 }, colors::lime, 1.5f },
           { { 9, 9 }, { 10, 3 }, colors::lime, 1.5f },
           { { 7, 14 }, { 14, 3 }, colors::green, 1.5f },
           { { 5, 19 }, { 18, 3 }, colors::green, 1.5f } }}, 5 },
    Entry { TileDecorations::Style::SunkenLog, colors::bark, "sunken log driftwood trunk timber wood lake forest swamp",
        {{ { { 3, 12 }, { 20, 9 }, colors::bark, 4 },
           { { 18, 12 }, { 7, 9 }, colors::pale, 3.5f },
           { { 20, 15 }, { 3, 3 }, colors::bark, 1.5f },
           { { 7, 9 }, { 8, 5 }, colors::moss, 2.5f } }}, 4 },
    Entry { TileDecorations::Style::DrownedRoots, colors::bark, "drowned roots stump tree wood swamp mangrove lake forest",
        {{ { { 9, 5 }, { 10, 12 }, colors::bark, 3 },
           { { 10, 4 }, { 8, 4 }, colors::pale, 2 },
           { { 4, 14 }, { 4, 11 }, colors::bark, 2 },
           { { 12, 15 }, { 4, 10 }, colors::bark, 2 },
           { { 20, 14 }, { 4, 11 }, colors::bark, 2 } }}, 5 },
    Entry { TileDecorations::Style::MossyBoulders, colors::grey, "mossy boulders rocks stones river lake moss",
        {{ { { 4, 8 }, { 14, 14 }, colors::grey, 6 },
           { { 15, 14 }, { 10, 9 }, colors::warm, 4.5f },
           { { 3, 18 }, { 7, 6 }, colors::blue, 3 },
           { { 7, 7 }, { 8, 5 }, colors::moss, 2.5f } }}, 4 },
    Entry { TileDecorations::Style::BranchCoral, colors::red, "branching coral staghorn reef sea tropical beach",
        {{ { { 12, 8 }, { 4, 17 }, colors::red, 2 },
           { { 6, 5 }, { 3, 10 }, colors::red, 1.5f },
           { { 6, 13 }, { 8, 3 }, colors::red, 1.5f },
           { { 20, 4 }, { 3, 12 }, colors::orange, 1.5f },
           { { 14, 14 }, { 9, 3 }, colors::orange, 1.5f } }}, 5 },
    Entry { TileDecorations::Style::BrainCoral, colors::yellow, "brain coral tube sponge reef sea tropical beach",
        {{ { { 3, 12 }, { 15, 12 }, colors::yellow, 6 },
           { { 6, 15 }, { 9, 2 }, colors::olive, 1 },
           { { 5, 19 }, { 11, 2 }, colors::olive, 1 },
           { { 18, 7 }, { 4, 17 }, colors::teal, 1.5f },
           { { 23, 11 }, { 3, 13 }, colors::teal, 1.5f } }}, 5 },
    Entry { TileDecorations::Style::SeaFan, colors::violet, "sea fans gorgonian coral reef sea tropical",
        {{ { { 4, 5 }, { 20, 13 }, colors::violet, 6.5f },
           { { 8, 8 }, { 2, 8 }, colors::ink, 1 },
           { { 13, 6 }, { 2, 18 }, colors::ink, 1 },
           { { 18, 8 }, { 2, 8 }, colors::ink, 1 },
           { { 10, 22 }, { 8, 3 }, colors::grey, 1.5f } }}, 5 },
    Entry { TileDecorations::Style::Starfish, colors::orange, "starfish sea star urchins beach sand sea",
        {{ { { 9, 3 }, { 3, 9 }, colors::orange, 1.5f },
           { { 3, 9 }, { 15, 4 }, colors::orange, 2 },
           { { 5, 12 }, { 4, 8 }, colors::orange, 2 },
           { { 12, 12 }, { 4, 8 }, colors::orange, 2 },
           { { 17, 16 }, { 8, 8 }, colors::ink, 4 } }}, 5 },
    Entry { TileDecorations::Style::GiantClam, colors::blue, "giant clams shell oyster reef sea pearl",
        {{ { { 3, 14 }, { 22, 9 }, colors::shell, 4 },
           { { 3, 10 }, { 22, 5 }, colors::shell, 2.5f },
           { { 5, 11 }, { 18, 5 }, colors::deep, 2.5f },
           { { 7, 12 }, { 14, 2 }, colors::ice, 1 } }}, 4 },
    Entry { TileDecorations::Style::TreasureChest, colors::brass, "treasure chest gold coins gems pirate shipwreck loot",
        {{ { { 4, 6 }, { 20, 8 }, colors::plank, 3 },
           { { 4, 14 }, { 20, 10 }, colors::plank, 1 },
           { { 4, 13 }, { 20, 2 }, colors::brass, 0 },
           { { 7, 6 }, { 2, 18 }, colors::brass, 0 },
           { { 19, 6 }, { 2, 18 }, colors::brass, 0 },
           { { 12, 12 }, { 4, 5 }, colors::brass, 1 } }}, 6 },
    Entry { TileDecorations::Style::IceShards, colors::ice, "ice shards crystals frozen winter snow glacier",
        {{ { { 11, 3 }, { 6, 21 }, colors::ice, 2 },
           { { 5, 10 }, { 5, 14 }, colors::deep, 2 },
           { { 18, 8 }, { 5, 16 }, colors::deep, 2 },
           { { 3, 22 }, { 22, 3 }, colors::shell, 1.5f } }}, 4 },
    Entry { TileDecorations::Style::SunkenJars, colors::clay, "sunken jars pots amphora vase pottery desert ruins",
        {{ { { 8, 10 }, { 13, 14 }, colors::clay, 5.5f },
           { { 11, 5 }, { 7, 6 }, colors::clay, 1 },
           { { 10, 4 }, { 9, 2 }, colors::pale, 1 },
           { { 8, 15 }, { 13, 2 }, colors::glaze, 0 } }}, 4 },
    Entry { TileDecorations::Style::MineralTerrace, colors::pool, "mineral terraces hot spring pools travertine geyser desert",
        {{ { { 3, 15 }, { 22, 9 }, colors::rim, 4 },
           { { 5, 16 }, { 18, 5 }, colors::pool, 2.5f },
           { { 8, 8 }, { 12, 8 }, colors::shell, 3.5f },
           { { 10, 9 }, { 8, 4 }, colors::pool, 2 } }}, 4 },
    Entry { TileDecorations::Style::LavaVent, colors::glow, "lava vents volcano hydrothermal black smoker volcanic magma",
        {{ { { 5, 14 }, { 18, 11 }, colors::lava, 3 },
           { { 8, 8 }, { 12, 9 }, colors::lava, 2 },
           { { 10, 5 }, { 8, 4 }, colors::glow, 1.5f },
           { { 12, 8 }, { 2, 10 }, colors::glow, 1 },
           { { 17, 8 }, { 2, 6 }, colors::glow, 1 } }}, 5 },
    Entry { TileDecorations::Style::TubeWorms, colors::red, "tube worms giant hydrothermal deep sea volcanic",
        {{ { { 5, 11 }, { 4, 14 }, colors::tube, 1.5f },
           { { 12, 7 }, { 4, 18 }, colors::tube, 1.5f },
           { { 19, 12 }, { 4, 13 }, colors::tube, 1.5f },
           { { 4, 6 }, { 6, 6 }, colors::red, 3 },
           { { 11, 2 }, { 6, 6 }, colors::red, 3 },
           { { 18, 7 }, { 6, 6 }, colors::red, 3 } }}, 6 },
    Entry { TileDecorations::Style::FallenColumn, colors::marble, "fallen columns pillar marble ruins temple ancient greek roman",
        {{ { { 4, 5 }, { 9, 19 }, colors::marble, 1 },
           { { 6, 6 }, { 1.5f, 17 }, colors::shade, 0 },
           { { 9.5f, 6 }, { 1.5f, 17 }, colors::shade, 0 },
           { { 12, 16 }, { 13, 8 }, colors::marble, 1 },
           { { 13, 18 }, { 11, 1.5f }, colors::shade, 0 },
           { { 13, 21 }, { 11, 1.5f }, colors::shade, 0 } }}, 6 },
};

[[nodiscard]] constexpr const Entry* find(TileDecorations::Style style)
{
    for (const Entry& entry : entries) {
        if (entry.style == style) return &entry;
    }
    return nullptr;
}

} // namespace sokoban::makerUnderwaterPalette
