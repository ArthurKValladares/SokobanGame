#pragma once

#include "engine/Math.hpp"

namespace sokoban::config {

// Thin silhouettes in display pixels, independent of camera distance and
// internal render scale. Color is linear RGB, before the output transform.
inline constexpr float interactionOutlineWidthPixels = 3.375f;
inline constexpr Vec4 interactionOutlineColor { 0.018f, 0.030f, 0.075f, 1.0f };

// How a piece shows through what stands in front of it: a light line just
// inside its edge with a dark one round it, which reads on snow and in the
// dark of a portal, over a faint fill. The widths are in display pixels, too.
struct OccludedPieceStyle {
    Vec4 fill {};
    // The fill is stronger toward the edges of the shape.
    bool shaded = false;
    Vec4 line {};
    float lineWidthPixels = 0.0f;
    Vec4 border {};
    float borderWidthPixels = 0.0f;
    // The share of an object that has to be hidden before any of it shows,
    // and the share from which it shows at full strength. In between it fades
    // in, so that a hero who breathes at the limit does not flicker. Zero
    // shows whatever is hidden.
    float shownFrom = 0.0f;
    float shownInFull = 0.0f;
};
inline constexpr OccludedPieceStyle occludedPieceOutline {
    .fill = { 0.80f, 0.90f, 1.0f, 0.10f },
    .line = { 0.80f, 0.90f, 1.0f, 0.90f },
    .lineWidthPixels = 2.75f,
    .border = { 0.018f, 0.030f, 0.075f, 0.55f },
    .borderWidthPixels = 1.5f,
    .shownFrom = 0.75f,
    .shownInFull = 0.80f,
};
// The debug view's, which has to be found at a glance.
inline constexpr OccludedPieceStyle occludedPieceHighlight {
    .fill = { 1.0f, 0.63f, 0.12f, 0.8f },
    .shaded = true,
};

} // namespace sokoban::config
