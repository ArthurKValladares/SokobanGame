// Headless tests for the ground splat paint canvas: brush shape, falloff,
// opacity accumulation, stroke interpolation, and undo snapshots. No renderer,
// no window, no editor - this is where the painting maths is pinned down.

#include "TestHarness.hpp"

#include "engine/SplatCanvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <vector>

namespace {

using namespace sokoban;

constexpr uint32_t texelsPerTile = SplatCanvas::texelsPerTile;

// A stroke through the points, as part of the one under way if there is one.
bool paintPoints(SplatCanvas& canvas, std::initializer_list<Vec2> points, const SplatBrush& brush, uint32_t seed = 1)
{
    bool changed = false;
    const auto paint = [&](const SplatDab& dab) { changed |= canvas.stampDab(dab, brush); };
    SplatStroke path(brush, seed);
    for (const Vec2 point : points) path.moveTo(point, paint);
    path.lift(paint);
    return changed;
}

bool paintLine(SplatCanvas& canvas, Vec2 from, Vec2 to, const SplatBrush& brush)
{
    return paintPoints(canvas, { from, to }, brush);
}

std::vector<SplatDab> dabsAlong(std::initializer_list<Vec2> points, const SplatBrush& brush, uint32_t seed = 1)
{
    std::vector<SplatDab> dabs;
    const auto keep = [&](const SplatDab& dab) { dabs.push_back(dab); };
    SplatStroke path(brush, seed);
    for (const Vec2 point : points) path.moveTo(point, keep);
    path.lift(keep);
    return dabs;
}

uint32_t weightSum(const SplatCanvas& canvas, uint32_t x, uint32_t y)
{
    uint32_t sum = 0;
    for (uint32_t layer = 0; layer < SplatCanvas::layerCount; ++layer) sum += canvas.weightAt(x, y, layer);
    return sum;
}

bool everyTexelSumsToFull(const SplatCanvas& canvas)
{
    for (uint32_t y = 0; y < canvas.height(); ++y)
        for (uint32_t x = 0; x < canvas.width(); ++x)
            if (weightSum(canvas, x, y) != 255) return false;
    return true;
}

void testBoardSizingMatchesTheShaderConvention()
{
    TEST("boardSizingMatchesTheShaderConvention");
    const SplatCanvas canvas = SplatCanvas::createForBoard(9, 7);
    CHECK(canvas.width() == 9 * texelsPerTile);
    CHECK(canvas.height() == 7 * texelsPerTile);
    CHECK(!canvas.empty());

    // The shader recovers board coverage by dividing the texture's own size by
    // the same constant. If these disagree every stroke lands offset.
    CHECK(std::abs(canvas.boardTiles().x - 9.0f) < 0.001f);
    CHECK(std::abs(canvas.boardTiles().y - 7.0f) < 0.001f);

    const SplatCanvas zero = SplatCanvas::createForBoard(0, 0);
    CHECK(zero.empty());
}

void testStampPaintsARoundSpotAtTheRightPlace()
{
    TEST("stampPaintsARoundSpotAtTheRightPlace");
    SplatCanvas canvas = SplatCanvas::createForBoard(8, 8, 0);
    const SplatCanvas::Brush brush {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    };
    CHECK(canvas.stamp({ 4.0f, 4.0f }, brush));

    // Centre is fully painted.
    CHECK(canvas.weightAt(4 * texelsPerTile, 4 * texelsPerTile) == 255);
    // A point just inside the radius is painted, just outside is untouched.
    CHECK(canvas.weightAt(
              static_cast<uint32_t>(4.9f * texelsPerTile),
              4 * texelsPerTile) == 255);
    CHECK(canvas.weightAt(
              static_cast<uint32_t>(5.2f * texelsPerTile),
              4 * texelsPerTile) == 0);
    // Round, not square: the corner of the bounding box stays clean.
    CHECK(canvas.weightAt(
              static_cast<uint32_t>(4.9f * texelsPerTile),
              static_cast<uint32_t>(4.9f * texelsPerTile)) == 0);
    // Far side of the board is untouched.
    CHECK(canvas.weightAt(0, 0) == 0);
}

void testHardnessControlsTheEdgeFalloff()
{
    TEST("hardnessControlsTheEdgeFalloff");
    const auto weightAtRadiusFraction =
        [](float hardness, float fraction) {
            SplatCanvas canvas = SplatCanvas::createForBoard(8, 8, 0);
            canvas.stamp({ 4.0f, 4.0f }, {
                .radiusTiles = 2.0f,
                .hardness = hardness,
                .opacity = 1.0f,
                .color = SplatCanvas::BrushColor::White,
            });
            return canvas.weightAt(
                static_cast<uint32_t>((4.0f + 2.0f * fraction) * texelsPerTile),
                4 * texelsPerTile);
        };

    // A hard brush is flat to the rim; a soft one has already faded there.
    CHECK(weightAtRadiusFraction(1.0f, 0.9f) == 255);
    CHECK(weightAtRadiusFraction(0.0f, 0.9f) < 60);
    // Soft brushes are still solid at the very centre.
    CHECK(weightAtRadiusFraction(0.0f, 0.0f) == 255);
    // Falloff is monotonic outward.
    CHECK(weightAtRadiusFraction(0.5f, 0.6f) >= weightAtRadiusFraction(0.5f, 0.8f));
    CHECK(weightAtRadiusFraction(0.5f, 0.8f) >= weightAtRadiusFraction(0.5f, 0.95f));
    // Nothing lands outside the radius at any hardness.
    CHECK(weightAtRadiusFraction(1.0f, 1.1f) == 0);
    CHECK(weightAtRadiusFraction(0.0f, 1.1f) == 0);
}

void testOpacityBuildsUpAcrossStrokesNotWithinOne()
{
    TEST("opacityBuildsUpAcrossStrokesNotWithinOne");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 0);
    const SplatCanvas::Brush brush {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 0.5f,
        .color = SplatCanvas::BrushColor::White,
    };
    const uint32_t x = 2 * texelsPerTile;
    const uint32_t y = 2 * texelsPerTile;

    // The pointer is sampled every frame, so holding the button re-stamps the
    // same spot many times for one click. Within a stroke that must not build
    // up, or opacity would creep to full and hardness would harden.
    canvas.beginStroke();
    CHECK(canvas.stamp({ 2.0f, 2.0f }, brush));
    const uint8_t first = canvas.weightAt(x, y);
    CHECK(first > 120 && first < 135);
    for (int i = 0; i < 30; ++i) {
        // No further change: nothing to re-upload, nothing to see.
        CHECK(!canvas.stamp({ 2.0f, 2.0f }, brush));
    }
    CHECK(canvas.weightAt(x, y) == first);
    canvas.endStroke();

    // A second stroke does build on the first, which is how repeated dabs are
    // expected to darken.
    canvas.beginStroke();
    CHECK(canvas.stamp({ 2.0f, 2.0f }, brush));
    canvas.endStroke();
    const uint8_t second = canvas.weightAt(x, y);
    CHECK(second > first);
    CHECK(second < 255);

    for (int i = 0; i < 20; ++i) {
        canvas.beginStroke();
        canvas.stamp({ 2.0f, 2.0f }, brush);
        canvas.endStroke();
    }
    CHECK(canvas.weightAt(x, y) == 255);
}

void testHardnessSurvivesAHeldClick()
{
    TEST("hardnessSurvivesAHeldClick");
    // Regression: a click held for a handful of frames used to composite the
    // brush onto its own output every frame, driving 1-(1-f)^N to full. Soft
    // brushes turned into hard discs and every hardness looked alike, while
    // opacity merely saturated - which is exactly how it looked on screen.
    const auto profileAfter = [](int frames, float hardness) {
        SplatCanvas canvas = SplatCanvas::createForBoard(8, 8, 0);
        canvas.beginStroke();
        for (int i = 0; i < frames; ++i) {
            // A held click with no movement: from == to, every frame.
            paintLine(canvas, { 4.0f, 4.0f }, { 4.0f, 4.0f }, {
                .radiusTiles = 2.0f,
                .hardness = hardness,
                .opacity = 1.0f,
                .color = SplatCanvas::BrushColor::White,
            });
        }
        canvas.endStroke();
        return canvas.weights();
    };

    for (const float hardness : { 1.0f, 0.5f, 0.25f, 0.125f, 0.05f }) {
        // Holding longer must change nothing at all.
        CHECK(profileAfter(1, hardness) == profileAfter(8, hardness));
        CHECK(profileAfter(1, hardness) == profileAfter(60, hardness));
    }

    // And the hardness settings must stay clearly distinct after a held click.
    const auto midRadius = [&](float hardness) {
        const std::vector<uint8_t> weights = profileAfter(8, hardness);
        const uint32_t x = static_cast<uint32_t>(5.0f * texelsPerTile);
        const uint32_t y = 4 * texelsPerTile;
        return weights[(static_cast<std::size_t>(y) * 8 * texelsPerTile + x) * 4 + 1];
    };
    CHECK(midRadius(1.0f) == 255);
    CHECK(midRadius(0.25f) < 220);
    CHECK(midRadius(0.05f) < midRadius(0.25f));
    // A soft brush is still solid dead centre.
    const std::vector<uint8_t> soft = profileAfter(8, 0.05f);
    CHECK(soft[(static_cast<std::size_t>(4 * texelsPerTile) * 8 * texelsPerTile +
              4 * texelsPerTile) * 4 + 1] == 255);
}

void testCoverageAtMatchesWhatStampingWrites()
{
    TEST("coverageAtMatchesWhatStampingWrites");
    // The editor's brush preview is drawn from coverageAt. If it ever drifts
    // from what stamping does, the preview would look authoritative and be
    // wrong - worse than not having one - so pin them to each other.
    for (const float hardness : { 1.0f, 0.5f, 0.25f, 0.05f, 0.0f }) {
        for (const float opacity : { 1.0f, 0.5f, 0.125f }) {
            const SplatCanvas::Brush brush {
                .radiusTiles = 2.0f,
                .hardness = hardness,
                .opacity = opacity,
                .color = SplatCanvas::BrushColor::White,
            };
            SplatCanvas canvas = SplatCanvas::createForBoard(8, 8, 0);
            canvas.stamp({ 4.0f, 4.0f }, brush);

            for (const float offset : { 0.0f, 0.5f, 1.0f, 1.5f, 1.9f, 2.5f }) {
                const auto x = static_cast<uint32_t>(
                    (4.0f + offset) * texelsPerTile);
                const uint32_t y = 4 * texelsPerTile;
                // Stamping measures from the texel's centre in both axes: the
                // row is also half a texel below the brush centre, not exactly
                // level with it.
                const float dx =
                    (static_cast<float>(x) + 0.5f) / texelsPerTile - 4.0f;
                const float dy =
                    (static_cast<float>(y) + 0.5f) / texelsPerTile - 4.0f;
                const Vec2 sampled { dx, dy };

                const uint8_t painted = canvas.weightAt(x, y);
                const auto expected = static_cast<uint8_t>(std::clamp(
                    std::lround(SplatCanvas::coverageAt(sampled, brush) * 255.0f),
                    0L, 255L));
                CHECK(painted == expected);
            }
        }
    }

    // Degenerate brushes cover nothing, so the preview draws nothing.
    CHECK(SplatCanvas::coverageAt({}, { .radiusTiles = 0.0f }) == 0.0f);
    CHECK(SplatCanvas::coverageAt({ 5.0f, 0.0f }, { .radiusTiles = 1.0f }) == 0.0f);
    // Coverage never exceeds the brush's opacity, which is what makes the
    // preview's alpha meaningful.
    CHECK(SplatCanvas::coverageAt({}, {
        .radiusTiles = 2.0f, .hardness = 1.0f, .opacity = 0.4f }) <= 0.4f + 1e-5f);
}

void testOverlappingStampsInOneStrokeDoNotDarken()
{
    TEST("overlappingStampsInOneStrokeDoNotDarken");
    // Dragging back and forth over the same ground, or the heavy overlap
    // between consecutive stamps along a line, must paint at brush strength
    // rather than compounding into a darker streak.
    SplatCanvas canvas = SplatCanvas::createForBoard(8, 4, 0);
    const SplatCanvas::Brush brush {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 0.4f,
        .color = SplatCanvas::BrushColor::White,
    };
    canvas.beginStroke();
    paintLine(canvas, { 1.0f, 2.0f }, { 7.0f, 2.0f }, brush);
    const uint8_t single = canvas.weightAt(4 * texelsPerTile, 2 * texelsPerTile);
    paintLine(canvas, { 7.0f, 2.0f }, { 1.0f, 2.0f }, brush);
    paintLine(canvas, { 1.0f, 2.0f }, { 7.0f, 2.0f }, brush);
    canvas.endStroke();
    CHECK(canvas.weightAt(4 * texelsPerTile, 2 * texelsPerTile) == single);

    // The line is also even along its length rather than darker where stamps
    // piled up.
    for (uint32_t tile = 2; tile <= 6; ++tile) {
        CHECK(canvas.weightAt(tile * texelsPerTile, 2 * texelsPerTile) == single);
    }
}

void testBlackAndWhitePaintInOppositeDirections()
{
    TEST("blackAndWhitePaintInOppositeDirections");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 255);
    const uint32_t x = 2 * texelsPerTile;
    const uint32_t y = 2 * texelsPerTile;
    CHECK(canvas.weightAt(x, y) == 255);

    CHECK(canvas.stamp({ 2.0f, 2.0f }, {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::Black,
    }));
    CHECK(canvas.weightAt(x, y) == 0);

    CHECK(canvas.stamp({ 2.0f, 2.0f }, {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    }));
    CHECK(canvas.weightAt(x, y) == 255);

    // Painting white over an already-white spot leaves the covered interior
    // untouched. The anti-aliased rim is only partially covered, so it keeps
    // converging for a few strokes before settling - at which point the whole
    // stamp is a genuine no-op and the editor can skip the re-upload and the
    // undo entry.
    const SplatCanvas::Brush white {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    };
    bool settled = false;
    for (int i = 0; i < 20 && !settled; ++i) {
        settled = !canvas.stamp({ 2.0f, 2.0f }, white);
        CHECK(canvas.weightAt(x, y) == 255);
    }
    CHECK(settled);
}

void testStrokesAreContinuous()
{
    TEST("strokesAreContinuous");
    SplatCanvas canvas = SplatCanvas::createForBoard(16, 4, 0);
    const SplatCanvas::Brush brush {
        .radiusTiles = 0.5f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    };
    // A fast drag jumps many tiles between frames; the gap must still be
    // filled, or strokes come out as a row of dots.
    CHECK(paintLine(canvas, { 1.0f, 2.0f }, { 15.0f, 2.0f }, brush));

    for (uint32_t tile = 1; tile <= 15; ++tile) {
        CHECK(canvas.weightAt(tile * texelsPerTile, 2 * texelsPerTile) == 255);
    }
    // Both endpoints land.
    CHECK(canvas.weightAt(1 * texelsPerTile, 2 * texelsPerTile) == 255);
    CHECK(canvas.weightAt(15 * texelsPerTile, 2 * texelsPerTile) == 255);
    // The line has thickness but does not bleed a whole tile away.
    CHECK(canvas.weightAt(8 * texelsPerTile, 0) == 0);
}

void testZeroLengthLineStillPaints()
{
    TEST("zeroLengthLineStillPaints");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 0);
    // A click with no drag: from == to must not divide by zero or no-op.
    CHECK(paintLine(canvas, { 2.0f, 2.0f }, { 2.0f, 2.0f }, {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    }));
    CHECK(canvas.weightAt(2 * texelsPerTile, 2 * texelsPerTile) == 255);
}

void testStrokesClipAtTheBoardEdge()
{
    TEST("strokesClipAtTheBoardEdge");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 0);
    const SplatCanvas::Brush brush {
        .radiusTiles = 2.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    };
    // Centred on the corner: half the brush is off-canvas. Must paint the
    // in-bounds part and not wrap to the far edge or read out of bounds.
    CHECK(canvas.stamp({ 0.0f, 0.0f }, brush));
    CHECK(canvas.weightAt(0, 0) == 255);
    CHECK(canvas.weightAt(canvas.width() - 1, canvas.height() - 1) == 0);
    CHECK(canvas.weightAt(canvas.width() - 1, 0) == 0);

    // Entirely outside: nothing changes, and nothing crashes.
    SplatCanvas untouched = SplatCanvas::createForBoard(4, 4, 0);
    CHECK(!untouched.stamp({ -50.0f, -50.0f }, brush));
    CHECK(!untouched.stamp({ 500.0f, 500.0f }, brush));
}

void testDegenerateBrushesAreRejected()
{
    TEST("degenerateBrushesAreRejected");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 0);
    CHECK(!canvas.stamp({ 2.0f, 2.0f }, { .radiusTiles = 0.0f }));
    CHECK(!canvas.stamp({ 2.0f, 2.0f }, { .radiusTiles = -1.0f }));
    CHECK(!canvas.stamp({ 2.0f, 2.0f }, {
        .radiusTiles = 1.0f, .hardness = 1.0f, .opacity = 0.0f }));
    CHECK(canvas.weightAt(2 * texelsPerTile, 2 * texelsPerTile) == 0);
}

void testSnapshotRestoreRoundTrips()
{
    TEST("snapshotRestoreRoundTrips");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 0);
    const std::vector<uint8_t> before = canvas.snapshot();

    canvas.stamp({ 2.0f, 2.0f }, {
        .radiusTiles = 1.0f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    });
    CHECK(canvas.weightAt(2 * texelsPerTile, 2 * texelsPerTile) == 255);

    CHECK(canvas.restore(before));
    CHECK(canvas.weightAt(2 * texelsPerTile, 2 * texelsPerTile) == 0);
    CHECK(canvas.snapshot() == before);

    // A snapshot from a differently sized canvas must be refused rather than
    // resizing or partially applying.
    const SplatCanvas other = SplatCanvas::createForBoard(8, 8, 0);
    CHECK(!canvas.restore(other.snapshot()));
    CHECK(canvas.width() == 4 * texelsPerTile);
}

void testResizeToBoardFromTheLeftAndTop()
{
    TEST("resizeToBoardFromTheLeftAndTop");
    const auto original = [] {
        SplatCanvas canvas = SplatCanvas::createForBoard(4, 3, 0);
        const SplatCanvas::Brush brush { .radiusTiles = 0.4f, .hardness = 1.0f, .opacity = 1.0f,
            .color = SplatCanvas::BrushColor::White };
        canvas.stamp({ 1.5f, 1.5f }, brush);
        canvas.stamp({ 3.9f, 2.5f }, brush);
        canvas.stamp({ 0.1f, 0.1f }, brush);
        return canvas;
    }();
    // Every texel of the cells in both boards, wherever they moved to.
    const auto kept = [&](const SplatCanvas& canvas, GridPosition origin, std::optional<uint8_t> fill) {
        for (uint32_t y = 0; y < canvas.height(); ++y) {
            for (uint32_t x = 0; x < canvas.width(); ++x) {
                const int sourceX = static_cast<int>(x) + origin.x * static_cast<int>(texelsPerTile);
                const int sourceY = static_cast<int>(y) + origin.y * static_cast<int>(texelsPerTile);
                const int nearestX = std::clamp(sourceX, 0, static_cast<int>(original.width()) - 1);
                const int nearestY = std::clamp(sourceY, 0, static_cast<int>(original.height()) - 1);
                const uint8_t expected = fill && (nearestX != sourceX || nearestY != sourceY) ? *fill
                    : original.weightAt(static_cast<uint32_t>(nearestX), static_cast<uint32_t>(nearestY));
                if (canvas.weightAt(x, y) != expected) return false;
            }
        }
        return true;
    };
    struct Case { uint32_t width; uint32_t height; GridPosition origin; };
    for (const auto& resize : { Case { 6, 4, { -2, -1 } }, Case { 6, 5, { -1, -1 } }, Case { 3, 2, { 1, 1 } },
             Case { 2, 5, { 1, -2 } }, Case { 4, 3, { 1, 0 } }, Case { 2, 2, { 9, 0 } } }) {
        // New cells take the given paint, or without one the nearest.
        for (const auto fill : { std::optional<uint8_t>(7), std::optional<uint8_t>() }) {
            SplatCanvas canvas = original;
            CHECK(canvas.resizeToBoard(resize.width, resize.height, fill, resize.origin));
            CHECK(canvas.width() == resize.width * texelsPerTile && canvas.height() == resize.height * texelsPerTile);
            CHECK(kept(canvas, resize.origin, fill));
        }
    }
}

void testResizeToBoardKeepsPaintAnchoredAtTheOrigin()
{
    TEST("resizeToBoardKeepsPaintAnchoredAtTheOrigin");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4, 0);
    const SplatCanvas::Brush brush {
        .radiusTiles = 0.4f,
        .hardness = 1.0f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    };
    canvas.stamp({ 0.5f, 0.5f }, brush);
    canvas.stamp({ 3.5f, 3.5f }, brush);

    // Growing keeps everything and fills the new strip with base material.
    CHECK(canvas.resizeToBoard(6, 5));
    CHECK(canvas.width() == 6 * texelsPerTile);
    CHECK(canvas.height() == 5 * texelsPerTile);
    CHECK(std::abs(canvas.boardTiles().x - 6.0f) < 0.001f);
    // Both original marks are still where they were, in the same tiles.
    CHECK(canvas.weightAt(
        static_cast<uint32_t>(0.5f * texelsPerTile),
        static_cast<uint32_t>(0.5f * texelsPerTile)) == 255);
    CHECK(canvas.weightAt(
        static_cast<uint32_t>(3.5f * texelsPerTile),
        static_cast<uint32_t>(3.5f * texelsPerTile)) == 255);
    // New area is blank rather than a smear of the old edge.
    CHECK(canvas.weightAt(5 * texelsPerTile, 4 * texelsPerTile) == 0);

    // Shrinking crops; the surviving corner is untouched.
    CHECK(canvas.resizeToBoard(2, 2));
    CHECK(canvas.width() == 2 * texelsPerTile);
    CHECK(canvas.height() == 2 * texelsPerTile);
    CHECK(canvas.weightAt(
        static_cast<uint32_t>(0.5f * texelsPerTile),
        static_cast<uint32_t>(0.5f * texelsPerTile)) == 255);
    CHECK(canvas.weights().size() ==
        static_cast<std::size_t>(canvas.width()) * canvas.height() * 4);

    // Same size is not a change, and a degenerate board is refused.
    CHECK(!canvas.resizeToBoard(2, 2));
    CHECK(!canvas.resizeToBoard(0, 4));
    CHECK(!canvas.resizeToBoard(4, 0));
    CHECK(canvas.width() == 2 * texelsPerTile);

    // Painting still works, and lands correctly, after a resize.
    CHECK(canvas.stamp({ 1.5f, 1.5f }, brush));
    CHECK(canvas.weightAt(
        static_cast<uint32_t>(1.5f * texelsPerTile),
        static_cast<uint32_t>(1.5f * texelsPerTile)) == 255);
}

void testImageRoundTrip()
{
    TEST("imageRoundTrip");
    SplatCanvas canvas = SplatCanvas::createForBoard(3, 2, 0);
    canvas.stamp({ 1.5f, 1.0f }, {
        .radiusTiles = 0.75f,
        .hardness = 0.4f,
        .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White,
    });

    const ImageData image = canvas.toImage();
    CHECK(image.width == canvas.width());
    CHECK(image.height == canvas.height());
    CHECK(image.rgba.size() ==
        static_cast<std::size_t>(image.width) * image.height * 4);

    // RGBA are independent weights; alpha is zero while only layers 0/1 exist.
    const std::size_t sample =
        (static_cast<std::size_t>(1 * texelsPerTile) * image.width +
            static_cast<std::size_t>(1.5f * texelsPerTile)) * 4;
    CHECK(static_cast<uint8_t>(image.rgba[sample]) +
        static_cast<uint8_t>(image.rgba[sample + 1]) == 255);
    CHECK(image.rgba[sample + 2] == std::byte { 0 });
    CHECK(image.rgba[sample + 3] == std::byte { 0 });

    const std::optional<SplatCanvas> reloaded = SplatCanvas::fromImage(image);
    CHECK(reloaded.has_value());
    CHECK(reloaded->weights() == canvas.weights());

    // A map saved and reloaded must be paint-identical, or every editing
    // session would drift the ground slightly.
    CHECK(reloaded->width() == canvas.width());
    CHECK(reloaded->height() == canvas.height());
}

void testFromImageRejectsUnusableInput()
{
    TEST("fromImageRejectsUnusableInput");
    CHECK(!SplatCanvas::fromImage(ImageData {}).has_value());

    ImageData truncated;
    truncated.width = 4;
    truncated.height = 4;
    truncated.rgba.resize(8); // far short of 4*4*4
    CHECK(!SplatCanvas::fromImage(truncated).has_value());

    // A map authored at a different density is still usable; it just covers a
    // different number of tiles, which the shader derives the same way.
    ImageData odd;
    odd.width = 3;
    odd.height = 5;
    odd.sourceChannels = 1;
    odd.rgba.assign(3 * 5 * 4, static_cast<std::byte>(200));
    const std::optional<SplatCanvas> loaded = SplatCanvas::fromImage(odd);
    CHECK(loaded.has_value());
    CHECK(loaded->weightAt(0, 0) == 200);
    CHECK(loaded->weightAt(0, 0, 0) == 55);
    CHECK(loaded->weightAt(0, 0, 2) == 0);
    CHECK(loaded->weightAt(0, 0, 3) == 0);
}

void testFourLayerPaintingPreservesNormalizedWeightsAndUndo()
{
    TEST("fourLayerPaintingPreservesNormalizedWeightsAndUndo");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4);
    const uint32_t sample = 2 * texelsPerTile;
    const auto original = canvas.snapshot();
    for (const auto layer : { SplatCanvas::BrushColor::Layer1,
             SplatCanvas::BrushColor::Layer2, SplatCanvas::BrushColor::Layer3 }) {
        SplatCanvas::Brush brush {
            .radiusTiles = 1.0f, .hardness = 1.0f, .opacity = 0.5f, .color = layer,
        };
        canvas.beginStroke();
        CHECK(canvas.stamp({ 2.0f, 2.0f }, brush));
        const auto painted = canvas.snapshot();
        CHECK(!canvas.stamp({ 2.0f, 2.0f }, brush));
        CHECK(canvas.snapshot() == painted);
        canvas.endStroke();
        CHECK(canvas.weightAt(sample, sample, static_cast<uint32_t>(layer)) == 128);
        uint32_t sum = 0;
        for (uint32_t channel = 0; channel < 4; ++channel) {
            sum += canvas.weightAt(sample, sample, channel);
        }
        CHECK(sum == 255);
    }
    // Painting alpha must keep all four weights, including mixed blue/green,
    // across upload/import and snapshot/restore.
    const auto reloaded = SplatCanvas::fromImage(canvas.toImage());
    CHECK(reloaded && reloaded->weights() == canvas.weights());
    CHECK(canvas.weightAt(sample, sample, 1) > 0);
    CHECK(canvas.weightAt(sample, sample, 2) > 0);
    CHECK(canvas.weightAt(sample, sample, 3) == 128);
    CHECK(canvas.restore(original));
    CHECK(canvas.weightAt(sample, sample, 0) == 255);
    CHECK(canvas.weightAt(sample, sample, 3) == 0);
}

void testRgbaImportNormalizesAndDistinguishesAlphaFromLegacyGray()
{
    TEST("rgbaImportNormalizesAndDistinguishesAlphaFromLegacyGray");
    ImageData image;
    image.width = 3;
    image.height = 1;
    image.rgba = { std::byte { 100 }, std::byte { 100 }, std::byte { 100 }, std::byte { 100 },
        std::byte { 0 }, std::byte { 0 }, std::byte { 0 }, std::byte { 255 },
        std::byte { 0 }, std::byte { 0 }, std::byte { 0 }, std::byte { 0 } };
    const auto loaded = SplatCanvas::fromImage(image);
    CHECK(loaded.has_value());
    CHECK(loaded->weightAt(0, 0, 0) == 64);
    CHECK(loaded->weightAt(0, 0, 1) == 64);
    CHECK(loaded->weightAt(0, 0, 2) == 64);
    CHECK(loaded->weightAt(0, 0, 3) == 63);
    CHECK(loaded->weightAt(1, 0, 3) == 255);
    CHECK(loaded->weightAt(1, 0, 0) == 0);
    CHECK(loaded->weightAt(2, 0, 0) == 255);
    CHECK(loaded->weightAt(2, 0, 3) == 0);
}

void testRgbImportIgnoresSynthesizedOpaqueAlpha()
{
    TEST("rgbImportIgnoresSynthesizedOpaqueAlpha");
    ImageData image;
    image.width = 2;
    image.height = 1;
    image.sourceChannels = 3;
    image.rgba = { std::byte { 100 }, std::byte { 100 }, std::byte { 100 }, std::byte { 255 },
        std::byte { 0 }, std::byte { 0 }, std::byte { 255 }, std::byte { 255 } };
    const auto loaded = SplatCanvas::fromImage(image);
    CHECK(loaded.has_value());
    CHECK(loaded->weightAt(0, 0, 0) == 85);
    CHECK(loaded->weightAt(0, 0, 1) == 85);
    CHECK(loaded->weightAt(0, 0, 2) == 85);
    CHECK(loaded->weightAt(0, 0, 3) == 0);
    CHECK(loaded->weightAt(1, 0, 2) == 255);
    CHECK(loaded->weightAt(1, 0, 3) == 0);
}

void testDabsDoNotDependOnTheFrameRate()
{
    TEST("dabsDoNotDependOnTheFrameRate");
    const SplatBrush brush { .radiusTiles = 0.5f, .spacing = 0.5f, .scatter = 1.0f, .sizeJitter = 0.5f,
        .angleJitter = 1.0f };
    const auto once = dabsAlong({ { 1, 1 }, { 5, 1 } }, brush);
    const auto often = dabsAlong({ { 1, 1 }, { 1.1f, 1 }, { 1.13f, 1 }, { 2.7f, 1 }, { 4.9f, 1 }, { 5, 1 } }, brush);
    CHECK(once.size() == 17);
    CHECK(often.size() == once.size());
    for (std::size_t i = 0; i < std::min(once.size(), often.size()); ++i) {
        CHECK(distance(once[i].center, often[i].center) < 0.001f);
        CHECK(std::abs(once[i].radiusTiles - often[i].radiusTiles) < 0.001f);
        CHECK(distance(once[i].center, { 1.0f + 0.25f * static_cast<float>(i), 1.0f }) <= 0.501f);
        CHECK(once[i].radiusTiles <= 0.5f && once[i].radiusTiles >= 0.25f);
    }
    CHECK(distance(dabsAlong({ { 1, 1 }, { 5, 1 } }, brush, 2)[3].center, once[3].center) > 0.001f);
    // A click is one dab, whether or not the tip waits to see where it goes.
    CHECK(dabsAlong({ { 1, 1 } }, brush).size() == 1);
    CHECK(dabsAlong({ { 1, 1 } }, { .followStroke = true }).size() == 1);
    // A pointer that jumps far away does not cost a dab for every step.
    CHECK(dabsAlong({ { 0, 0 }, { 1.0e6f, 0 } }, { .radiusTiles = 0.1f }).size() < 5000);
}

void testFollowingAndSmoothedStrokes()
{
    TEST("followingAndSmoothedStrokes");
    for (const auto& dab : dabsAlong({ { 1, 1 }, { 1, 4 } }, { .angleDegrees = 10.0f, .followStroke = true }))
        CHECK(std::abs(dab.angleDegrees - 100.0f) < 0.01f);

    // The paint trails the pointer by the length of the string, and a shake
    // shorter than that leaves no trace. Lifting pulls it all the way.
    const SplatBrush brush { .radiusTiles = 0.4f, .smoothing = 1.0f };
    std::vector<SplatDab> dabs;
    const auto keep = [&](const SplatDab& dab) { dabs.push_back(dab); };
    SplatStroke path(brush, 1);
    path.moveTo({ 1, 1 }, keep);
    path.moveTo({ 1.5f, 1.5f }, keep);
    path.moveTo({ 0.6f, 0.8f }, keep);
    CHECK(dabs.size() == 1);
    path.moveTo({ 6, 1 }, keep);
    CHECK(dabs.back().center.x <= 5.001f && dabs.back().center.x > 4.8f);
    path.lift(keep);
    CHECK(dabs.back().center.x > 5.89f && dabs.back().center.x <= 6.001f);
}

void testTipsHaveTheirShapes()
{
    TEST("tipsHaveTheirShapes");
    using Tip = SplatBrush::Tip;
    const SplatBrush square { .radiusTiles = 1.0f, .hardness = 1.0f, .tip = Tip::Square };
    CHECK(SplatCanvas::coverageAt({ 0.9f, 0.9f }, square) == 1.0f);
    CHECK(SplatCanvas::coverageAt({ 1.1f, 0.0f }, square) == 0.0f);
    auto diamond = square;
    diamond.angleDegrees = 45.0f;
    CHECK(SplatCanvas::coverageAt({ 0.9f, 0.9f }, diamond) == 0.0f);
    CHECK(SplatCanvas::coverageAt({ 1.3f, 0.0f }, diamond) == 1.0f);

    // Every tip stays inside its outline and its reach, at any angle, and
    // covers some of the ground without filling what it should break up.
    for (const Tip tip : { Tip::Round, Tip::Square, Tip::Splatter, Tip::Bristle }) {
        for (const float angle : { 0.0f, 30.0f, 200.0f }) {
            const SplatBrush brush { .hardness = 0.8f, .tip = tip, .angleDegrees = angle };
            const SplatDabShape shape(SplatDab::of(brush, {}), brush);
            int covered = 0;
            int inside = 0;
            for (float y = -48; y <= 48; ++y) {
                for (float x = -48; x <= 48; ++x) {
                    const float coverage = shape.coverage({ x, y });
                    CHECK(coverage >= 0.0f && coverage <= 1.0f);
                    const float away = length(Vec2 { x, y });
                    const bool within = away == 0.0f || away <= shape.edgeTexels(Vec2 { x, y } / away);
                    inside += within;
                    covered += coverage > 0.5f;
                    if (!within) CHECK(coverage == 0.0f);
                    if (std::max(std::abs(x), std::abs(y)) > shape.extentTexels()) CHECK(coverage == 0.0f);
                }
            }
            const float part = static_cast<float>(covered) / static_cast<float>(inside);
            CHECK(part > 0.2f);
            if (tip == Tip::Splatter || tip == Tip::Bristle) CHECK(part < 0.75f);
        }
    }
}

void testFlowBuildsUpToTheOpacity()
{
    TEST("flowBuildsUpToTheOpacity");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4);
    const SplatBrush brush { .hardness = 1.0f, .opacity = 0.8f, .flow = 0.25f };
    canvas.beginStroke();
    uint8_t before = 0;
    for (int dab = 0; dab < 4; ++dab) {
        CHECK(canvas.stamp({ 2, 2 }, brush));
        CHECK(canvas.weightAt(64, 64) > before);
        before = canvas.weightAt(64, 64);
    }
    CHECK(before == 204);
    CHECK(!canvas.stamp({ 2, 2 }, brush));
    canvas.endStroke();
}

void testGrainLeavesGapsThatStayInPlace()
{
    TEST("grainLeavesGapsThatStayInPlace");
    const SplatBrush brush { .radiusTiles = 1.5f, .hardness = 0.5f, .grain = 0.8f };
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4);
    CHECK(canvas.stamp({ 2, 2 }, brush));
    int bare = 0;
    int solid = 0;
    for (uint32_t y = 30; y < 98; ++y) {
        for (uint32_t x = 30; x < 98; ++x) {
            bare += canvas.weightAt(x, y) < 40;
            solid += canvas.weightAt(x, y) > 215;
        }
    }
    CHECK(bare > 200 && solid > 200);
    const auto once = canvas.snapshot();
    for (int again = 0; again < 3; ++again) (void)canvas.stamp({ 2, 2 }, brush);
    int filled = 0;
    for (std::size_t i = 1; i < once.size(); i += 4) filled += once[i] == 0 && canvas.weights()[i] != 0;
    CHECK(filled == 0);

    // Two maps that are given their places continue the pattern of one.
    SplatCanvas west = SplatCanvas::createForBoard(2, 4);
    SplatCanvas east = SplatCanvas::createForBoard(2, 4);
    west.beginStroke({ 0, 0 });
    east.beginStroke({ 2, 0 });
    (void)west.stamp({ 2, 2 }, brush);
    (void)east.stamp({ 0, 2 }, brush);
    CHECK(canvas.restore(once));
    for (uint32_t y = 0; y < 128; ++y) {
        CHECK(west.weightAt(63, y) == canvas.weightAt(63, y));
        CHECK(east.weightAt(0, y) == canvas.weightAt(64, y));
    }
}

void testProtectedLayersKeepTheirWeight()
{
    TEST("protectedLayersKeepTheirWeight");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4);
    using enum SplatBrush::Color;
    CHECK(canvas.stamp({ 2, 2 }, { .radiusTiles = 1.0f, .hardness = 0.2f, .opacity = 0.7f, .color = Layer2 }));
    const auto before = canvas;
    const SplatBrush over { .radiusTiles = 3.0f, .hardness = 1.0f, .color = Layer3, .protectedLayers = 1u << 2 };
    CHECK(canvas.stamp({ 2, 2 }, over));
    for (uint32_t y = 0; y < canvas.height(); ++y)
        for (uint32_t x = 0; x < canvas.width(); ++x)
            CHECK(canvas.weightAt(x, y, 2) == before.weightAt(x, y, 2));
    CHECK(canvas.weightAt(64, 64, 0) == 0 && canvas.weightAt(64, 64, 3) == 255 - before.weightAt(64, 64, 2));
    auto smooth = over;
    smooth.tool = SplatBrush::Tool::Smooth;
    (void)canvas.stamp({ 2, 2 }, smooth);
    CHECK(canvas.weightAt(64, 64, 2) == before.weightAt(64, 64, 2));
    CHECK(everyTexelSumsToFull(canvas));
    // Nor does a fill replace one.
    CHECK(!canvas.fill({ 2, 2 }, { .color = Layer0, .tool = SplatBrush::Tool::Fill, .protectedLayers = 0xf }));
}

void testSmoothingEvensOutAnEdge()
{
    TEST("smoothingEvensOutAnEdge");
    SplatCanvas canvas = SplatCanvas::createForBoard(4, 4);
    const SplatBrush hard { .radiusTiles = 2.0f, .hardness = 1.0f, .tip = SplatBrush::Tip::Square };
    CHECK(canvas.stamp({ 0, 2 }, hard)); // The left half.
    const auto before = canvas;
    const auto steepest = [](const SplatCanvas& of) {
        int most = 0;
        for (uint32_t x = 1; x < of.width(); ++x)
            most = std::max(most, std::abs(of.weightAt(x, 64) - of.weightAt(x - 1, 64)));
        return most;
    };
    const SplatBrush smooth { .radiusTiles = 1.0f, .tool = SplatBrush::Tool::Smooth };
    CHECK(canvas.stamp({ 2, 2 }, smooth));
    CHECK(steepest(before) > 100 && steepest(canvas) < 40);
    CHECK(everyTexelSumsToFull(canvas));
    // It adds no texture where there is one alone, and none that is not there.
    CHECK(canvas.weightAt(8, 64) == 255 && canvas.weightAt(120, 64) == 0);
    CHECK(canvas.weightAt(64, 64, 2) == 0 && canvas.weightAt(64, 64, 3) == 0);
    SplatCanvas plain = SplatCanvas::createForBoard(4, 4);
    CHECK(!plain.stamp({ 2, 2 }, smooth));
    // The edge of the canvas keeps its match with the map next door.
    SplatCanvas atEdge = before;
    CHECK(!atEdge.stamp({ 4, 2 }, { .radiusTiles = 0.5f, .tool = SplatBrush::Tool::Smooth }));
}

void testFillReplacesOnePatch()
{
    TEST("fillReplacesOnePatch");
    using enum SplatBrush::Color;
    SplatCanvas canvas = SplatCanvas::createForBoard(8, 4);
    const SplatBrush spot { .radiusTiles = 1.0f, .hardness = 0.3f, .color = Layer1 };
    CHECK(canvas.stamp({ 2, 2 }, spot));
    CHECK(canvas.stamp({ 6, 2 }, spot));
    const auto before = canvas;
    CHECK(canvas.strongestAt({ 2, 2 }) == Layer1 && canvas.strongestAt({ 4, 2 }) == Layer0);
    CHECK(!canvas.strongestAt({ -0.1f, 2 }) && !canvas.strongestAt({ 8, 2 }));
    CHECK(!canvas.strongestAt({ std::numeric_limits<float>::quiet_NaN(), 0 }));

    const SplatBrush fill { .color = Layer2, .tool = SplatBrush::Tool::Fill };
    CHECK(canvas.fill({ 2, 2 }, fill));
    // The spot changes texture with its soft edge, and the other spot stays.
    for (uint32_t y = 0; y < canvas.height(); ++y) {
        for (uint32_t x = 0; x < canvas.width(); ++x) {
            const bool filled = x < 4 * texelsPerTile;
            CHECK(canvas.weightAt(x, y, 0) == before.weightAt(x, y, 0));
            CHECK(canvas.weightAt(x, y, filled ? 2 : 1) == before.weightAt(x, y, 1));
        }
    }
    CHECK(!canvas.fill({ 2, 2 }, fill));
    CHECK(!canvas.fill({ 20, 2 }, fill));
    auto half = fill;
    half.color = Layer3;
    half.opacity = 0.5f;
    CHECK(canvas.fill({ 4, 0.5f }, half));
    CHECK(canvas.weightAt(4 * texelsPerTile, 16, 3) == 128 && canvas.weightAt(4 * texelsPerTile, 16, 0) == 127);
    CHECK(everyTexelSumsToFull(canvas));
}

void testBrushNumbersAndPresets()
{
    TEST("brushNumbersAndPresets");
    CHECK(validSplatBrush({}));
    for (const auto& field : splatBrushFields) {
        SplatBrush brush;
        for (const float bad : { field.minimum - 0.01f, field.maximum + 0.01f, std::numeric_limits<float>::quiet_NaN() }) {
            brush.*field.value = bad;
            CHECK(!validSplatBrush(brush));
        }
        stepSplatBrush(brush = {}, field.field, 1000);
        CHECK(brush.*field.value == field.maximum);
        stepSplatBrush(brush, field.field, -1000);
        CHECK(brush.*field.value == field.minimum);
    }
    SplatBrush mine { .radiusTiles = 3.0f, .opacity = 0.4f, .color = SplatBrush::Color::Layer3, .smoothing = 0.5f,
        .protectedLayers = 2 };
    for (const auto& preset : splatBrushPresets) {
        const auto brush = withSplatPreset(mine, preset);
        CHECK(validSplatBrush(brush));
        CHECK(brush.radiusTiles == 3.0f && brush.opacity == 0.4f && brush.color == mine.color &&
            brush.smoothing == 0.5f && brush.protectedLayers == 2);
        CHECK(withSplatPreset(brush, preset) == brush);
        SplatCanvas canvas = SplatCanvas::createForBoard(8, 4);
        CHECK(paintLine(canvas, { 1, 2 }, { 7, 2 }, brush));
        CHECK(everyTexelSumsToFull(canvas));
        SplatBrushPreview preview;
        const auto shown = preview.stroke(brush);
        CHECK(std::ranges::count_if(shown, [](float cell) { return cell > 0.0f; }) > 200);
        CHECK(std::ranges::all_of(shown, [](float cell) { return cell >= 0.0f && cell <= 0.4f; }));
    }
    turnSplatBrush(mine, 350.0f);
    turnSplatBrush(mine, 15.0f);
    CHECK(std::abs(mine.angleDegrees - 5.0f) < 0.001f);
}

} // namespace

int main()
{
    testBoardSizingMatchesTheShaderConvention();
    testStampPaintsARoundSpotAtTheRightPlace();
    testHardnessControlsTheEdgeFalloff();
    testOpacityBuildsUpAcrossStrokesNotWithinOne();
    testHardnessSurvivesAHeldClick();
    testCoverageAtMatchesWhatStampingWrites();
    testOverlappingStampsInOneStrokeDoNotDarken();
    testBlackAndWhitePaintInOppositeDirections();
    testStrokesAreContinuous();
    testZeroLengthLineStillPaints();
    testStrokesClipAtTheBoardEdge();
    testDegenerateBrushesAreRejected();
    testSnapshotRestoreRoundTrips();
    testResizeToBoardKeepsPaintAnchoredAtTheOrigin();
    testResizeToBoardFromTheLeftAndTop();
    testImageRoundTrip();
    testFromImageRejectsUnusableInput();
    testFourLayerPaintingPreservesNormalizedWeightsAndUndo();
    testRgbaImportNormalizesAndDistinguishesAlphaFromLegacyGray();
    testRgbImportIgnoresSynthesizedOpaqueAlpha();
    testDabsDoNotDependOnTheFrameRate();
    testFollowingAndSmoothedStrokes();
    testTipsHaveTheirShapes();
    testFlowBuildsUpToTheOpacity();
    testGrainLeavesGapsThatStayInPlace();
    testProtectedLayersKeepTheirWeight();
    testSmoothingEvensOutAnEdge();
    testFillReplacesOnePatch();
    testBrushNumbersAndPresets();

    if (failures == 0) {
        std::cout << "SplatCanvasTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "SplatCanvasTests: "
              << failures << " of " << checks << " checks failed\n";
    return 1;
}
