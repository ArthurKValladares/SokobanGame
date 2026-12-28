#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include "engine/text/MakerText.hpp"

namespace sokoban::TileDecorations {

// Values are appended: a saved brush or setting may hold one.
enum class Style : uint8_t {
    Pebbles, Grass, Moss, Fence, Leaves, Flowers, Hedge, SnowDrift, SnowCap, Reeds, DryStone,
    SandDrift, Ferns, Shore, Scree, Tufts, Pine, LogRail, Rope, Wattle, IronRailing, SnowFence,
    // Whole-tile pieces for the bottom of water.
    Kelp, RibbonWeed, Pondweed, SunkenLog, DrownedRoots, MossyBoulders,
    BranchCoral, BrainCoral, SeaFan, Starfish, GiantClam, TreasureChest,
    IceShards, SunkenJars, MineralTerrace, LavaVent, TubeWorms, FallenColumn,
};
enum class Layout : uint8_t { Edge, Corner, Strip, End };

inline constexpr std::array styles {
    Style::Pebbles, Style::Scree, Style::Grass, Style::Moss, Style::Leaves,
    Style::Flowers, Style::Tufts, Style::Ferns, Style::Pine, Style::Reeds, Style::Shore,
    Style::Hedge, Style::DryStone,
    Style::SnowDrift, Style::SandDrift, Style::SnowCap, Style::Fence,
    Style::LogRail, Style::Rope, Style::Wattle, Style::IronRailing, Style::SnowFence,
    Style::Kelp, Style::RibbonWeed, Style::Pondweed, Style::SunkenLog,
    Style::DrownedRoots, Style::MossyBoulders, Style::BranchCoral, Style::BrainCoral,
    Style::SeaFan, Style::Starfish, Style::GiantClam, Style::TreasureChest,
    Style::IceShards, Style::SunkenJars, Style::MineralTerrace, Style::LavaVent,
    Style::TubeWorms, Style::FallenColumn,
};
inline constexpr std::array layouts {
    Layout::Edge, Layout::Corner, Layout::Strip, Layout::End,
};
inline constexpr uint8_t variantCount = 4;

struct Brush {
    Style style = Style::Grass;
    Layout layout = Layout::Edge;
    uint8_t variant = 0;
    uint8_t quarterTurns = 0;
    // In Random mode, variant is the stable preview for the next placement.
    bool randomVariation = false;

    bool operator==(const Brush&) const = default;
};

struct Entry {
    Style style;
    Layout layout;
    uint8_t variant;
    std::string_view model;
};

inline constexpr std::array<Entry, 352> catalog {{
    { Style::Pebbles, Layout::Edge, 0, "TileDecorationPebblesEdge01" },
    { Style::Pebbles, Layout::Edge, 1, "TileDecorationPebblesEdge02" },
    { Style::Pebbles, Layout::Edge, 2, "TileDecorationPebblesEdge03" },
    { Style::Pebbles, Layout::Edge, 3, "TileDecorationPebblesEdge04" },
    { Style::Pebbles, Layout::Corner, 0, "TileDecorationPebblesCorner01" },
    { Style::Pebbles, Layout::Corner, 1, "TileDecorationPebblesCorner02" },
    { Style::Pebbles, Layout::Corner, 2, "TileDecorationPebblesCorner03" },
    { Style::Pebbles, Layout::Corner, 3, "TileDecorationPebblesCorner04" },
    { Style::Pebbles, Layout::Strip, 0, "TileDecorationPebblesStrip01" },
    { Style::Pebbles, Layout::Strip, 1, "TileDecorationPebblesStrip02" },
    { Style::Pebbles, Layout::Strip, 2, "TileDecorationPebblesStrip03" },
    { Style::Pebbles, Layout::Strip, 3, "TileDecorationPebblesStrip04" },
    { Style::Pebbles, Layout::End, 0, "TileDecorationPebblesEnd01" },
    { Style::Pebbles, Layout::End, 1, "TileDecorationPebblesEnd02" },
    { Style::Pebbles, Layout::End, 2, "TileDecorationPebblesEnd03" },
    { Style::Pebbles, Layout::End, 3, "TileDecorationPebblesEnd04" },
    { Style::Grass, Layout::Edge, 0, "TileDecorationGrassEdge01" },
    { Style::Grass, Layout::Edge, 1, "TileDecorationGrassEdge02" },
    { Style::Grass, Layout::Edge, 2, "TileDecorationGrassEdge03" },
    { Style::Grass, Layout::Edge, 3, "TileDecorationGrassEdge04" },
    { Style::Grass, Layout::Corner, 0, "TileDecorationGrassCorner01" },
    { Style::Grass, Layout::Corner, 1, "TileDecorationGrassCorner02" },
    { Style::Grass, Layout::Corner, 2, "TileDecorationGrassCorner03" },
    { Style::Grass, Layout::Corner, 3, "TileDecorationGrassCorner04" },
    { Style::Grass, Layout::Strip, 0, "TileDecorationGrassStrip01" },
    { Style::Grass, Layout::Strip, 1, "TileDecorationGrassStrip02" },
    { Style::Grass, Layout::Strip, 2, "TileDecorationGrassStrip03" },
    { Style::Grass, Layout::Strip, 3, "TileDecorationGrassStrip04" },
    { Style::Grass, Layout::End, 0, "TileDecorationGrassEnd01" },
    { Style::Grass, Layout::End, 1, "TileDecorationGrassEnd02" },
    { Style::Grass, Layout::End, 2, "TileDecorationGrassEnd03" },
    { Style::Grass, Layout::End, 3, "TileDecorationGrassEnd04" },
    { Style::Moss, Layout::Edge, 0, "TileDecorationMossEdge01" },
    { Style::Moss, Layout::Edge, 1, "TileDecorationMossEdge02" },
    { Style::Moss, Layout::Edge, 2, "TileDecorationMossEdge03" },
    { Style::Moss, Layout::Edge, 3, "TileDecorationMossEdge04" },
    { Style::Moss, Layout::Corner, 0, "TileDecorationMossCorner01" },
    { Style::Moss, Layout::Corner, 1, "TileDecorationMossCorner02" },
    { Style::Moss, Layout::Corner, 2, "TileDecorationMossCorner03" },
    { Style::Moss, Layout::Corner, 3, "TileDecorationMossCorner04" },
    { Style::Moss, Layout::Strip, 0, "TileDecorationMossStrip01" },
    { Style::Moss, Layout::Strip, 1, "TileDecorationMossStrip02" },
    { Style::Moss, Layout::Strip, 2, "TileDecorationMossStrip03" },
    { Style::Moss, Layout::Strip, 3, "TileDecorationMossStrip04" },
    { Style::Moss, Layout::End, 0, "TileDecorationMossEnd01" },
    { Style::Moss, Layout::End, 1, "TileDecorationMossEnd02" },
    { Style::Moss, Layout::End, 2, "TileDecorationMossEnd03" },
    { Style::Moss, Layout::End, 3, "TileDecorationMossEnd04" },
    { Style::Leaves, Layout::Edge, 0, "TileDecorationLeavesEdge01" },
    { Style::Leaves, Layout::Edge, 1, "TileDecorationLeavesEdge02" },
    { Style::Leaves, Layout::Edge, 2, "TileDecorationLeavesEdge03" },
    { Style::Leaves, Layout::Edge, 3, "TileDecorationLeavesEdge04" },
    { Style::Leaves, Layout::Corner, 0, "TileDecorationLeavesCorner01" },
    { Style::Leaves, Layout::Corner, 1, "TileDecorationLeavesCorner02" },
    { Style::Leaves, Layout::Corner, 2, "TileDecorationLeavesCorner03" },
    { Style::Leaves, Layout::Corner, 3, "TileDecorationLeavesCorner04" },
    { Style::Leaves, Layout::Strip, 0, "TileDecorationLeavesStrip01" },
    { Style::Leaves, Layout::Strip, 1, "TileDecorationLeavesStrip02" },
    { Style::Leaves, Layout::Strip, 2, "TileDecorationLeavesStrip03" },
    { Style::Leaves, Layout::Strip, 3, "TileDecorationLeavesStrip04" },
    { Style::Leaves, Layout::End, 0, "TileDecorationLeavesEnd01" },
    { Style::Leaves, Layout::End, 1, "TileDecorationLeavesEnd02" },
    { Style::Leaves, Layout::End, 2, "TileDecorationLeavesEnd03" },
    { Style::Leaves, Layout::End, 3, "TileDecorationLeavesEnd04" },
    { Style::Flowers, Layout::Edge, 0, "TileDecorationFlowersEdge01" },
    { Style::Flowers, Layout::Edge, 1, "TileDecorationFlowersEdge02" },
    { Style::Flowers, Layout::Edge, 2, "TileDecorationFlowersEdge03" },
    { Style::Flowers, Layout::Edge, 3, "TileDecorationFlowersEdge04" },
    { Style::Flowers, Layout::Corner, 0, "TileDecorationFlowersCorner01" },
    { Style::Flowers, Layout::Corner, 1, "TileDecorationFlowersCorner02" },
    { Style::Flowers, Layout::Corner, 2, "TileDecorationFlowersCorner03" },
    { Style::Flowers, Layout::Corner, 3, "TileDecorationFlowersCorner04" },
    { Style::Flowers, Layout::Strip, 0, "TileDecorationFlowersStrip01" },
    { Style::Flowers, Layout::Strip, 1, "TileDecorationFlowersStrip02" },
    { Style::Flowers, Layout::Strip, 2, "TileDecorationFlowersStrip03" },
    { Style::Flowers, Layout::Strip, 3, "TileDecorationFlowersStrip04" },
    { Style::Flowers, Layout::End, 0, "TileDecorationFlowersEnd01" },
    { Style::Flowers, Layout::End, 1, "TileDecorationFlowersEnd02" },
    { Style::Flowers, Layout::End, 2, "TileDecorationFlowersEnd03" },
    { Style::Flowers, Layout::End, 3, "TileDecorationFlowersEnd04" },
    { Style::Hedge, Layout::Edge, 0, "TileDecorationHedgeEdge01" },
    { Style::Hedge, Layout::Edge, 1, "TileDecorationHedgeEdge02" },
    { Style::Hedge, Layout::Edge, 2, "TileDecorationHedgeEdge03" },
    { Style::Hedge, Layout::Edge, 3, "TileDecorationHedgeEdge04" },
    { Style::Hedge, Layout::Corner, 0, "TileDecorationHedgeCorner01" },
    { Style::Hedge, Layout::Corner, 1, "TileDecorationHedgeCorner02" },
    { Style::Hedge, Layout::Corner, 2, "TileDecorationHedgeCorner03" },
    { Style::Hedge, Layout::Corner, 3, "TileDecorationHedgeCorner04" },
    { Style::Hedge, Layout::Strip, 0, "TileDecorationHedgeStrip01" },
    { Style::Hedge, Layout::Strip, 1, "TileDecorationHedgeStrip02" },
    { Style::Hedge, Layout::Strip, 2, "TileDecorationHedgeStrip03" },
    { Style::Hedge, Layout::Strip, 3, "TileDecorationHedgeStrip04" },
    { Style::Hedge, Layout::End, 0, "TileDecorationHedgeEnd01" },
    { Style::Hedge, Layout::End, 1, "TileDecorationHedgeEnd02" },
    { Style::Hedge, Layout::End, 2, "TileDecorationHedgeEnd03" },
    { Style::Hedge, Layout::End, 3, "TileDecorationHedgeEnd04" },
    { Style::SnowDrift, Layout::Edge, 0, "TileDecorationSnowDriftEdge01" },
    { Style::SnowDrift, Layout::Edge, 1, "TileDecorationSnowDriftEdge02" },
    { Style::SnowDrift, Layout::Edge, 2, "TileDecorationSnowDriftEdge03" },
    { Style::SnowDrift, Layout::Edge, 3, "TileDecorationSnowDriftEdge04" },
    { Style::SnowDrift, Layout::Corner, 0, "TileDecorationSnowDriftCorner01" },
    { Style::SnowDrift, Layout::Corner, 1, "TileDecorationSnowDriftCorner02" },
    { Style::SnowDrift, Layout::Corner, 2, "TileDecorationSnowDriftCorner03" },
    { Style::SnowDrift, Layout::Corner, 3, "TileDecorationSnowDriftCorner04" },
    { Style::SnowDrift, Layout::Strip, 0, "TileDecorationSnowDriftStrip01" },
    { Style::SnowDrift, Layout::Strip, 1, "TileDecorationSnowDriftStrip02" },
    { Style::SnowDrift, Layout::Strip, 2, "TileDecorationSnowDriftStrip03" },
    { Style::SnowDrift, Layout::Strip, 3, "TileDecorationSnowDriftStrip04" },
    { Style::SnowDrift, Layout::End, 0, "TileDecorationSnowDriftEnd01" },
    { Style::SnowDrift, Layout::End, 1, "TileDecorationSnowDriftEnd02" },
    { Style::SnowDrift, Layout::End, 2, "TileDecorationSnowDriftEnd03" },
    { Style::SnowDrift, Layout::End, 3, "TileDecorationSnowDriftEnd04" },
    { Style::SnowCap, Layout::Edge, 0, "TileDecorationSnowCapEdge01" },
    { Style::SnowCap, Layout::Edge, 1, "TileDecorationSnowCapEdge02" },
    { Style::SnowCap, Layout::Edge, 2, "TileDecorationSnowCapEdge03" },
    { Style::SnowCap, Layout::Edge, 3, "TileDecorationSnowCapEdge04" },
    { Style::SnowCap, Layout::Corner, 0, "TileDecorationSnowCapCorner01" },
    { Style::SnowCap, Layout::Corner, 1, "TileDecorationSnowCapCorner02" },
    { Style::SnowCap, Layout::Corner, 2, "TileDecorationSnowCapCorner03" },
    { Style::SnowCap, Layout::Corner, 3, "TileDecorationSnowCapCorner04" },
    { Style::SnowCap, Layout::Strip, 0, "TileDecorationSnowCapStrip01" },
    { Style::SnowCap, Layout::Strip, 1, "TileDecorationSnowCapStrip02" },
    { Style::SnowCap, Layout::Strip, 2, "TileDecorationSnowCapStrip03" },
    { Style::SnowCap, Layout::Strip, 3, "TileDecorationSnowCapStrip04" },
    { Style::SnowCap, Layout::End, 0, "TileDecorationSnowCapEnd01" },
    { Style::SnowCap, Layout::End, 1, "TileDecorationSnowCapEnd02" },
    { Style::SnowCap, Layout::End, 2, "TileDecorationSnowCapEnd03" },
    { Style::SnowCap, Layout::End, 3, "TileDecorationSnowCapEnd04" },
    { Style::Reeds, Layout::Edge, 0, "TileDecorationReedsEdge01" },
    { Style::Reeds, Layout::Edge, 1, "TileDecorationReedsEdge02" },
    { Style::Reeds, Layout::Edge, 2, "TileDecorationReedsEdge03" },
    { Style::Reeds, Layout::Edge, 3, "TileDecorationReedsEdge04" },
    { Style::Reeds, Layout::Corner, 0, "TileDecorationReedsCorner01" },
    { Style::Reeds, Layout::Corner, 1, "TileDecorationReedsCorner02" },
    { Style::Reeds, Layout::Corner, 2, "TileDecorationReedsCorner03" },
    { Style::Reeds, Layout::Corner, 3, "TileDecorationReedsCorner04" },
    { Style::Reeds, Layout::Strip, 0, "TileDecorationReedsStrip01" },
    { Style::Reeds, Layout::Strip, 1, "TileDecorationReedsStrip02" },
    { Style::Reeds, Layout::Strip, 2, "TileDecorationReedsStrip03" },
    { Style::Reeds, Layout::Strip, 3, "TileDecorationReedsStrip04" },
    { Style::Reeds, Layout::End, 0, "TileDecorationReedsEnd01" },
    { Style::Reeds, Layout::End, 1, "TileDecorationReedsEnd02" },
    { Style::Reeds, Layout::End, 2, "TileDecorationReedsEnd03" },
    { Style::Reeds, Layout::End, 3, "TileDecorationReedsEnd04" },
    { Style::DryStone, Layout::Edge, 0, "TileDecorationDryStoneEdge01" },
    { Style::DryStone, Layout::Edge, 1, "TileDecorationDryStoneEdge02" },
    { Style::DryStone, Layout::Edge, 2, "TileDecorationDryStoneEdge03" },
    { Style::DryStone, Layout::Edge, 3, "TileDecorationDryStoneEdge04" },
    { Style::DryStone, Layout::Corner, 0, "TileDecorationDryStoneCorner01" },
    { Style::DryStone, Layout::Corner, 1, "TileDecorationDryStoneCorner02" },
    { Style::DryStone, Layout::Corner, 2, "TileDecorationDryStoneCorner03" },
    { Style::DryStone, Layout::Corner, 3, "TileDecorationDryStoneCorner04" },
    { Style::DryStone, Layout::Strip, 0, "TileDecorationDryStoneStrip01" },
    { Style::DryStone, Layout::Strip, 1, "TileDecorationDryStoneStrip02" },
    { Style::DryStone, Layout::Strip, 2, "TileDecorationDryStoneStrip03" },
    { Style::DryStone, Layout::Strip, 3, "TileDecorationDryStoneStrip04" },
    { Style::DryStone, Layout::End, 0, "TileDecorationDryStoneEnd01" },
    { Style::DryStone, Layout::End, 1, "TileDecorationDryStoneEnd02" },
    { Style::DryStone, Layout::End, 2, "TileDecorationDryStoneEnd03" },
    { Style::DryStone, Layout::End, 3, "TileDecorationDryStoneEnd04" },
    { Style::SandDrift, Layout::Edge, 0, "TileDecorationSandDriftEdge01" },
    { Style::SandDrift, Layout::Edge, 1, "TileDecorationSandDriftEdge02" },
    { Style::SandDrift, Layout::Edge, 2, "TileDecorationSandDriftEdge03" },
    { Style::SandDrift, Layout::Edge, 3, "TileDecorationSandDriftEdge04" },
    { Style::SandDrift, Layout::Corner, 0, "TileDecorationSandDriftCorner01" },
    { Style::SandDrift, Layout::Corner, 1, "TileDecorationSandDriftCorner02" },
    { Style::SandDrift, Layout::Corner, 2, "TileDecorationSandDriftCorner03" },
    { Style::SandDrift, Layout::Corner, 3, "TileDecorationSandDriftCorner04" },
    { Style::SandDrift, Layout::Strip, 0, "TileDecorationSandDriftStrip01" },
    { Style::SandDrift, Layout::Strip, 1, "TileDecorationSandDriftStrip02" },
    { Style::SandDrift, Layout::Strip, 2, "TileDecorationSandDriftStrip03" },
    { Style::SandDrift, Layout::Strip, 3, "TileDecorationSandDriftStrip04" },
    { Style::SandDrift, Layout::End, 0, "TileDecorationSandDriftEnd01" },
    { Style::SandDrift, Layout::End, 1, "TileDecorationSandDriftEnd02" },
    { Style::SandDrift, Layout::End, 2, "TileDecorationSandDriftEnd03" },
    { Style::SandDrift, Layout::End, 3, "TileDecorationSandDriftEnd04" },
    { Style::Ferns, Layout::Edge, 0, "TileDecorationFernsEdge01" },
    { Style::Ferns, Layout::Edge, 1, "TileDecorationFernsEdge02" },
    { Style::Ferns, Layout::Edge, 2, "TileDecorationFernsEdge03" },
    { Style::Ferns, Layout::Edge, 3, "TileDecorationFernsEdge04" },
    { Style::Ferns, Layout::Corner, 0, "TileDecorationFernsCorner01" },
    { Style::Ferns, Layout::Corner, 1, "TileDecorationFernsCorner02" },
    { Style::Ferns, Layout::Corner, 2, "TileDecorationFernsCorner03" },
    { Style::Ferns, Layout::Corner, 3, "TileDecorationFernsCorner04" },
    { Style::Ferns, Layout::Strip, 0, "TileDecorationFernsStrip01" },
    { Style::Ferns, Layout::Strip, 1, "TileDecorationFernsStrip02" },
    { Style::Ferns, Layout::Strip, 2, "TileDecorationFernsStrip03" },
    { Style::Ferns, Layout::Strip, 3, "TileDecorationFernsStrip04" },
    { Style::Ferns, Layout::End, 0, "TileDecorationFernsEnd01" },
    { Style::Ferns, Layout::End, 1, "TileDecorationFernsEnd02" },
    { Style::Ferns, Layout::End, 2, "TileDecorationFernsEnd03" },
    { Style::Ferns, Layout::End, 3, "TileDecorationFernsEnd04" },
    { Style::Shore, Layout::Edge, 0, "TileDecorationShoreEdge01" },
    { Style::Shore, Layout::Edge, 1, "TileDecorationShoreEdge02" },
    { Style::Shore, Layout::Edge, 2, "TileDecorationShoreEdge03" },
    { Style::Shore, Layout::Edge, 3, "TileDecorationShoreEdge04" },
    { Style::Shore, Layout::Corner, 0, "TileDecorationShoreCorner01" },
    { Style::Shore, Layout::Corner, 1, "TileDecorationShoreCorner02" },
    { Style::Shore, Layout::Corner, 2, "TileDecorationShoreCorner03" },
    { Style::Shore, Layout::Corner, 3, "TileDecorationShoreCorner04" },
    { Style::Shore, Layout::Strip, 0, "TileDecorationShoreStrip01" },
    { Style::Shore, Layout::Strip, 1, "TileDecorationShoreStrip02" },
    { Style::Shore, Layout::Strip, 2, "TileDecorationShoreStrip03" },
    { Style::Shore, Layout::Strip, 3, "TileDecorationShoreStrip04" },
    { Style::Shore, Layout::End, 0, "TileDecorationShoreEnd01" },
    { Style::Shore, Layout::End, 1, "TileDecorationShoreEnd02" },
    { Style::Shore, Layout::End, 2, "TileDecorationShoreEnd03" },
    { Style::Shore, Layout::End, 3, "TileDecorationShoreEnd04" },
    { Style::Scree, Layout::Edge, 0, "TileDecorationScreeEdge01" },
    { Style::Scree, Layout::Edge, 1, "TileDecorationScreeEdge02" },
    { Style::Scree, Layout::Edge, 2, "TileDecorationScreeEdge03" },
    { Style::Scree, Layout::Edge, 3, "TileDecorationScreeEdge04" },
    { Style::Scree, Layout::Corner, 0, "TileDecorationScreeCorner01" },
    { Style::Scree, Layout::Corner, 1, "TileDecorationScreeCorner02" },
    { Style::Scree, Layout::Corner, 2, "TileDecorationScreeCorner03" },
    { Style::Scree, Layout::Corner, 3, "TileDecorationScreeCorner04" },
    { Style::Scree, Layout::Strip, 0, "TileDecorationScreeStrip01" },
    { Style::Scree, Layout::Strip, 1, "TileDecorationScreeStrip02" },
    { Style::Scree, Layout::Strip, 2, "TileDecorationScreeStrip03" },
    { Style::Scree, Layout::Strip, 3, "TileDecorationScreeStrip04" },
    { Style::Scree, Layout::End, 0, "TileDecorationScreeEnd01" },
    { Style::Scree, Layout::End, 1, "TileDecorationScreeEnd02" },
    { Style::Scree, Layout::End, 2, "TileDecorationScreeEnd03" },
    { Style::Scree, Layout::End, 3, "TileDecorationScreeEnd04" },
    { Style::Tufts, Layout::Edge, 0, "TileDecorationTuftsEdge01" },
    { Style::Tufts, Layout::Edge, 1, "TileDecorationTuftsEdge02" },
    { Style::Tufts, Layout::Edge, 2, "TileDecorationTuftsEdge03" },
    { Style::Tufts, Layout::Edge, 3, "TileDecorationTuftsEdge04" },
    { Style::Tufts, Layout::Corner, 0, "TileDecorationTuftsCorner01" },
    { Style::Tufts, Layout::Corner, 1, "TileDecorationTuftsCorner02" },
    { Style::Tufts, Layout::Corner, 2, "TileDecorationTuftsCorner03" },
    { Style::Tufts, Layout::Corner, 3, "TileDecorationTuftsCorner04" },
    { Style::Tufts, Layout::Strip, 0, "TileDecorationTuftsStrip01" },
    { Style::Tufts, Layout::Strip, 1, "TileDecorationTuftsStrip02" },
    { Style::Tufts, Layout::Strip, 2, "TileDecorationTuftsStrip03" },
    { Style::Tufts, Layout::Strip, 3, "TileDecorationTuftsStrip04" },
    { Style::Tufts, Layout::End, 0, "TileDecorationTuftsEnd01" },
    { Style::Tufts, Layout::End, 1, "TileDecorationTuftsEnd02" },
    { Style::Tufts, Layout::End, 2, "TileDecorationTuftsEnd03" },
    { Style::Tufts, Layout::End, 3, "TileDecorationTuftsEnd04" },
    { Style::Pine, Layout::Edge, 0, "TileDecorationPineEdge01" },
    { Style::Pine, Layout::Edge, 1, "TileDecorationPineEdge02" },
    { Style::Pine, Layout::Edge, 2, "TileDecorationPineEdge03" },
    { Style::Pine, Layout::Edge, 3, "TileDecorationPineEdge04" },
    { Style::Pine, Layout::Corner, 0, "TileDecorationPineCorner01" },
    { Style::Pine, Layout::Corner, 1, "TileDecorationPineCorner02" },
    { Style::Pine, Layout::Corner, 2, "TileDecorationPineCorner03" },
    { Style::Pine, Layout::Corner, 3, "TileDecorationPineCorner04" },
    { Style::Pine, Layout::Strip, 0, "TileDecorationPineStrip01" },
    { Style::Pine, Layout::Strip, 1, "TileDecorationPineStrip02" },
    { Style::Pine, Layout::Strip, 2, "TileDecorationPineStrip03" },
    { Style::Pine, Layout::Strip, 3, "TileDecorationPineStrip04" },
    { Style::Pine, Layout::End, 0, "TileDecorationPineEnd01" },
    { Style::Pine, Layout::End, 1, "TileDecorationPineEnd02" },
    { Style::Pine, Layout::End, 2, "TileDecorationPineEnd03" },
    { Style::Pine, Layout::End, 3, "TileDecorationPineEnd04" },
    { Style::Fence, Layout::Edge, 0, "TileDecorationFenceSlats01" },
    { Style::Fence, Layout::Edge, 1, "TileDecorationFenceSlats02" },
    { Style::Fence, Layout::Edge, 2, "TileDecorationFenceSlats03" },
    { Style::Fence, Layout::Edge, 3, "TileDecorationFenceSlats04" },
    { Style::LogRail, Layout::Edge, 0, "TileDecorationLogRailSection01" },
    { Style::LogRail, Layout::Edge, 1, "TileDecorationLogRailSection02" },
    { Style::LogRail, Layout::Edge, 2, "TileDecorationLogRailSection03" },
    { Style::LogRail, Layout::Edge, 3, "TileDecorationLogRailSection04" },
    { Style::Rope, Layout::Edge, 0, "TileDecorationRopeSection01" },
    { Style::Rope, Layout::Edge, 1, "TileDecorationRopeSection02" },
    { Style::Rope, Layout::Edge, 2, "TileDecorationRopeSection03" },
    { Style::Rope, Layout::Edge, 3, "TileDecorationRopeSection04" },
    { Style::Wattle, Layout::Edge, 0, "TileDecorationWattleSection01" },
    { Style::Wattle, Layout::Edge, 1, "TileDecorationWattleSection02" },
    { Style::Wattle, Layout::Edge, 2, "TileDecorationWattleSection03" },
    { Style::Wattle, Layout::Edge, 3, "TileDecorationWattleSection04" },
    { Style::IronRailing, Layout::Edge, 0, "TileDecorationIronRailingSection01" },
    { Style::IronRailing, Layout::Edge, 1, "TileDecorationIronRailingSection02" },
    { Style::IronRailing, Layout::Edge, 2, "TileDecorationIronRailingSection03" },
    { Style::IronRailing, Layout::Edge, 3, "TileDecorationIronRailingSection04" },
    { Style::SnowFence, Layout::Edge, 0, "TileDecorationSnowFenceSection01" },
    { Style::SnowFence, Layout::Edge, 1, "TileDecorationSnowFenceSection02" },
    { Style::SnowFence, Layout::Edge, 2, "TileDecorationSnowFenceSection03" },
    { Style::SnowFence, Layout::Edge, 3, "TileDecorationSnowFenceSection04" },
    { Style::Kelp, Layout::Edge, 0, "TileDecorationKelp01" },
    { Style::Kelp, Layout::Edge, 1, "TileDecorationKelp02" },
    { Style::Kelp, Layout::Edge, 2, "TileDecorationKelp03" },
    { Style::Kelp, Layout::Edge, 3, "TileDecorationKelp04" },
    { Style::RibbonWeed, Layout::Edge, 0, "TileDecorationRibbonWeed01" },
    { Style::RibbonWeed, Layout::Edge, 1, "TileDecorationRibbonWeed02" },
    { Style::RibbonWeed, Layout::Edge, 2, "TileDecorationRibbonWeed03" },
    { Style::RibbonWeed, Layout::Edge, 3, "TileDecorationRibbonWeed04" },
    { Style::Pondweed, Layout::Edge, 0, "TileDecorationPondweed01" },
    { Style::Pondweed, Layout::Edge, 1, "TileDecorationPondweed02" },
    { Style::Pondweed, Layout::Edge, 2, "TileDecorationPondweed03" },
    { Style::Pondweed, Layout::Edge, 3, "TileDecorationPondweed04" },
    { Style::SunkenLog, Layout::Edge, 0, "TileDecorationSunkenLog01" },
    { Style::SunkenLog, Layout::Edge, 1, "TileDecorationSunkenLog02" },
    { Style::SunkenLog, Layout::Edge, 2, "TileDecorationSunkenLog03" },
    { Style::SunkenLog, Layout::Edge, 3, "TileDecorationSunkenLog04" },
    { Style::DrownedRoots, Layout::Edge, 0, "TileDecorationDrownedRoots01" },
    { Style::DrownedRoots, Layout::Edge, 1, "TileDecorationDrownedRoots02" },
    { Style::DrownedRoots, Layout::Edge, 2, "TileDecorationDrownedRoots03" },
    { Style::DrownedRoots, Layout::Edge, 3, "TileDecorationDrownedRoots04" },
    { Style::MossyBoulders, Layout::Edge, 0, "TileDecorationMossyBoulders01" },
    { Style::MossyBoulders, Layout::Edge, 1, "TileDecorationMossyBoulders02" },
    { Style::MossyBoulders, Layout::Edge, 2, "TileDecorationMossyBoulders03" },
    { Style::MossyBoulders, Layout::Edge, 3, "TileDecorationMossyBoulders04" },
    { Style::BranchCoral, Layout::Edge, 0, "TileDecorationBranchCoral01" },
    { Style::BranchCoral, Layout::Edge, 1, "TileDecorationBranchCoral02" },
    { Style::BranchCoral, Layout::Edge, 2, "TileDecorationBranchCoral03" },
    { Style::BranchCoral, Layout::Edge, 3, "TileDecorationBranchCoral04" },
    { Style::BrainCoral, Layout::Edge, 0, "TileDecorationBrainCoral01" },
    { Style::BrainCoral, Layout::Edge, 1, "TileDecorationBrainCoral02" },
    { Style::BrainCoral, Layout::Edge, 2, "TileDecorationBrainCoral03" },
    { Style::BrainCoral, Layout::Edge, 3, "TileDecorationBrainCoral04" },
    { Style::SeaFan, Layout::Edge, 0, "TileDecorationSeaFan01" },
    { Style::SeaFan, Layout::Edge, 1, "TileDecorationSeaFan02" },
    { Style::SeaFan, Layout::Edge, 2, "TileDecorationSeaFan03" },
    { Style::SeaFan, Layout::Edge, 3, "TileDecorationSeaFan04" },
    { Style::Starfish, Layout::Edge, 0, "TileDecorationStarfish01" },
    { Style::Starfish, Layout::Edge, 1, "TileDecorationStarfish02" },
    { Style::Starfish, Layout::Edge, 2, "TileDecorationStarfish03" },
    { Style::Starfish, Layout::Edge, 3, "TileDecorationStarfish04" },
    { Style::GiantClam, Layout::Edge, 0, "TileDecorationGiantClam01" },
    { Style::GiantClam, Layout::Edge, 1, "TileDecorationGiantClam02" },
    { Style::GiantClam, Layout::Edge, 2, "TileDecorationGiantClam03" },
    { Style::GiantClam, Layout::Edge, 3, "TileDecorationGiantClam04" },
    { Style::TreasureChest, Layout::Edge, 0, "TileDecorationTreasureChest01" },
    { Style::TreasureChest, Layout::Edge, 1, "TileDecorationTreasureChest02" },
    { Style::TreasureChest, Layout::Edge, 2, "TileDecorationTreasureChest03" },
    { Style::TreasureChest, Layout::Edge, 3, "TileDecorationTreasureChest04" },
    { Style::IceShards, Layout::Edge, 0, "TileDecorationIceShards01" },
    { Style::IceShards, Layout::Edge, 1, "TileDecorationIceShards02" },
    { Style::IceShards, Layout::Edge, 2, "TileDecorationIceShards03" },
    { Style::IceShards, Layout::Edge, 3, "TileDecorationIceShards04" },
    { Style::SunkenJars, Layout::Edge, 0, "TileDecorationSunkenJars01" },
    { Style::SunkenJars, Layout::Edge, 1, "TileDecorationSunkenJars02" },
    { Style::SunkenJars, Layout::Edge, 2, "TileDecorationSunkenJars03" },
    { Style::SunkenJars, Layout::Edge, 3, "TileDecorationSunkenJars04" },
    { Style::MineralTerrace, Layout::Edge, 0, "TileDecorationMineralTerrace01" },
    { Style::MineralTerrace, Layout::Edge, 1, "TileDecorationMineralTerrace02" },
    { Style::MineralTerrace, Layout::Edge, 2, "TileDecorationMineralTerrace03" },
    { Style::MineralTerrace, Layout::Edge, 3, "TileDecorationMineralTerrace04" },
    { Style::LavaVent, Layout::Edge, 0, "TileDecorationLavaVent01" },
    { Style::LavaVent, Layout::Edge, 1, "TileDecorationLavaVent02" },
    { Style::LavaVent, Layout::Edge, 2, "TileDecorationLavaVent03" },
    { Style::LavaVent, Layout::Edge, 3, "TileDecorationLavaVent04" },
    { Style::TubeWorms, Layout::Edge, 0, "TileDecorationTubeWorms01" },
    { Style::TubeWorms, Layout::Edge, 1, "TileDecorationTubeWorms02" },
    { Style::TubeWorms, Layout::Edge, 2, "TileDecorationTubeWorms03" },
    { Style::TubeWorms, Layout::Edge, 3, "TileDecorationTubeWorms04" },
    { Style::FallenColumn, Layout::Edge, 0, "TileDecorationFallenColumn01" },
    { Style::FallenColumn, Layout::Edge, 1, "TileDecorationFallenColumn02" },
    { Style::FallenColumn, Layout::Edge, 2, "TileDecorationFallenColumn03" },
    { Style::FallenColumn, Layout::Edge, 3, "TileDecorationFallenColumn04" },
}};

// Fence posts are assembled at section endpoints, rather than selected as
// independent edge layouts. Keep their names discoverable for picking and UI.
inline constexpr std::array<std::string_view, variantCount> fencePostModels {
    "TileDecorationFencePost01", "TileDecorationFencePost02",
    "TileDecorationFencePost03", "TileDecorationFencePost04",
};

// Fences are sections stretched between posts placed on their own, so runs
// that meet share one post. The wooden Fence follows the faces of stone and
// cliff walls; the ground fences stand along a tile's own edges.
[[nodiscard]] constexpr bool isGroundFence(Style style)
{
    return style == Style::LogRail || style == Style::Rope || style == Style::Wattle ||
        style == Style::IronRailing || style == Style::SnowFence;
}

[[nodiscard]] constexpr bool isSectionStyle(Style style)
{
    return style == Style::Fence || isGroundFence(style);
}

// Stone, wood and iron that would stop somebody, and banks of rubble, snow or
// sand, which are taken for a low wall when nothing is behind them. They belong
// beside a static block or at an edge of the level (WallDecorations.hpp).
[[nodiscard]] constexpr bool looksLikeWall(Style style)
{
    return isSectionStyle(style) || style == Style::Hedge || style == Style::DryStone ||
        style == Style::Scree || style == Style::SnowDrift || style == Style::SandDrift;
}

// Pieces made for the bottom of water dress the whole tile, so they have no
// edge layouts; the catalog lists each under Edge. Painted on water, they go
// to the bed below it.
[[nodiscard]] constexpr bool isUnderwater(Style style)
{
    return style >= Style::Kelp && style <= Style::FallenColumn;
}

// How far a ground fence's line, and its end posts, stand in from the edges.
inline constexpr float groundFenceInset = .09f;

struct PostModels {
    Style style;
    std::array<std::string_view, variantCount> models;
};

inline constexpr std::array<PostModels, 6> postModels {{
    { Style::Fence, fencePostModels },
    { Style::LogRail, { "TileDecorationLogRailPost01", "TileDecorationLogRailPost02",
        "TileDecorationLogRailPost03", "TileDecorationLogRailPost04" } },
    { Style::Rope, { "TileDecorationRopePost01", "TileDecorationRopePost02",
        "TileDecorationRopePost03", "TileDecorationRopePost04" } },
    { Style::Wattle, { "TileDecorationWattlePost01", "TileDecorationWattlePost02",
        "TileDecorationWattlePost03", "TileDecorationWattlePost04" } },
    { Style::IronRailing, { "TileDecorationIronRailingPost01", "TileDecorationIronRailingPost02",
        "TileDecorationIronRailingPost03", "TileDecorationIronRailingPost04" } },
    { Style::SnowFence, { "TileDecorationSnowFencePost01", "TileDecorationSnowFencePost02",
        "TileDecorationSnowFencePost03", "TileDecorationSnowFencePost04" } },
}};

[[nodiscard]] constexpr std::string_view postModel(Style style, uint8_t variant)
{
    for (const PostModels& set : postModels) {
        if (set.style == style) return set.models[variant % variantCount];
    }
    return {};
}

[[nodiscard]] constexpr bool isFencePost(std::string_view model)
{
    for (const PostModels& set : postModels) {
        for (const auto name : set.models) {
            if (name == model) return true;
        }
    }
    return false;
}

[[nodiscard]] constexpr bool isFenceSlats(std::string_view model)
{
    for (const Entry& entry : catalog) {
        if (isSectionStyle(entry.style) && entry.model == model) return true;
    }
    return false;
}

[[nodiscard]] constexpr uint8_t edgeMask(Brush brush)
{
    constexpr std::array<uint8_t, 4> masks { 1, 3, 5, 11 };
    const auto layout = static_cast<std::size_t>(brush.layout);
    const unsigned mask = masks[layout < masks.size() ? layout : 0];
    const unsigned turns = brush.quarterTurns % 4;
    return static_cast<uint8_t>(((mask << turns) | (mask >> (4 - turns))) & 15);
}

[[nodiscard]] inline std::string_view styleLabel(Style style)
{
    switch (style) {
    case Style::Pebbles: return tr(MakerText::Pebbles);
    case Style::Grass: return tr(MakerText::Grass);
    case Style::Moss: return tr(MakerText::Moss);
    case Style::Leaves: return tr(MakerText::FallenLeaves);
    case Style::Flowers: return tr(MakerText::Wildflowers);
    case Style::Hedge: return tr(MakerText::BoxHedge);
    case Style::SnowDrift: return tr(MakerText::SnowDrift);
    case Style::SnowCap: return tr(MakerText::SnowCap);
    case Style::Reeds: return tr(MakerText::ReedsAndCattails);
    case Style::DryStone: return tr(MakerText::DryStoneWall);
    case Style::SandDrift: return tr(MakerText::SandDrift);
    case Style::Ferns: return tr(MakerText::MushroomsAndFerns);
    case Style::Shore: return tr(MakerText::ShellsAndDriftwood);
    case Style::Scree: return tr(MakerText::SlateScree);
    case Style::Tufts: return tr(MakerText::DryTuftsAndTwigs);
    case Style::Pine: return tr(MakerText::PineNeedlesAndCones);
    case Style::Fence: return tr(MakerText::Fence);
    case Style::LogRail: return tr(MakerText::LogRailFence);
    case Style::Rope: return tr(MakerText::RopeAndPost);
    case Style::Wattle: return tr(MakerText::WattleFence);
    case Style::IronRailing: return tr(MakerText::IronRailing);
    case Style::SnowFence: return tr(MakerText::SnowFence);
    case Style::Kelp: return tr(MakerText::Kelp);
    case Style::RibbonWeed: return tr(MakerText::RibbonWeed);
    case Style::Pondweed: return tr(MakerText::FeatheryPondweed);
    case Style::SunkenLog: return tr(MakerText::SunkenLog);
    case Style::DrownedRoots: return tr(MakerText::DrownedRoots);
    case Style::MossyBoulders: return tr(MakerText::MossyBoulders);
    case Style::BranchCoral: return tr(MakerText::BranchingCoral);
    case Style::BrainCoral: return tr(MakerText::BrainAndTubeCoral);
    case Style::SeaFan: return tr(MakerText::SeaFans);
    case Style::Starfish: return tr(MakerText::StarfishAndUrchins);
    case Style::GiantClam: return tr(MakerText::GiantClams);
    case Style::TreasureChest: return tr(MakerText::TreasureChest);
    case Style::IceShards: return tr(MakerText::IceShards);
    case Style::SunkenJars: return tr(MakerText::SunkenJars);
    case Style::MineralTerrace: return tr(MakerText::MineralTerraces);
    case Style::LavaVent: return tr(MakerText::LavaVents);
    case Style::TubeWorms: return tr(MakerText::TubeWorms);
    case Style::FallenColumn: return tr(MakerText::FallenColumns);
    }
    return tr(MakerText::Grass);
}

[[nodiscard]] inline std::string_view layoutLabel(Layout layout)
{
    switch (layout) {
    case Layout::Edge: return tr(MakerText::OneEdge);
    case Layout::Corner: return tr(MakerText::TwoAdjacentEdges);
    case Layout::Strip: return tr(MakerText::TwoOppositeEdges);
    case Layout::End: return tr(MakerText::ThreeEdges);
    }
    return tr(MakerText::OneEdge);
}

[[nodiscard]] constexpr Brush normalized(Brush brush)
{
    if (brush.style > Style::FallenColumn) {
        brush.style = Style::Grass;
    }
    if (brush.layout != Layout::Edge && brush.layout != Layout::Corner &&
        brush.layout != Layout::Strip && brush.layout != Layout::End) {
        brush.layout = Layout::Edge;
    }
    brush.variant %= variantCount;
    brush.quarterTurns %= 4;
    return brush;
}

[[nodiscard]] constexpr std::string_view modelName(Brush brush)
{
    brush = normalized(brush);
    for (const Entry& entry : catalog) {
        if (entry.style == brush.style &&
            (entry.layout == brush.layout || isSectionStyle(brush.style) ||
                isUnderwater(brush.style)) &&
            entry.variant == brush.variant) {
            return entry.model;
        }
    }
    return {};
}

[[nodiscard]] constexpr std::optional<Brush> brushForModel(std::string_view model)
{
    for (const Entry& entry : catalog) {
        if (entry.model == model) {
            return Brush { entry.style, entry.layout, entry.variant, 0 };
        }
    }
    for (const PostModels& set : postModels) {
        for (uint8_t variant = 0; variant < variantCount; ++variant) {
            if (set.models[variant] == model) {
                return Brush { set.style, Layout::Edge, variant, 0 };
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] constexpr bool isTileDecoration(std::string_view model)
{
    return brushForModel(model).has_value();
}

} // namespace sokoban::TileDecorations
