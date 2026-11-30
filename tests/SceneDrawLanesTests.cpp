// Covers the lane packing shared by the scene draws.
//
// This arithmetic used to live inside VulkanSceneRecorder's private draw
// methods, three and four copies deep, where nothing could reach it without a
// device and a command buffer. The values it produces are read by the shaders
// as raw floats in fixed slots, so a wrong one does not fail loudly - it
// renders. Hence the emphasis below on the exact channel each number lands in.

#include "TestHarness.hpp"

#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/VulkanRenderConstants.hpp"

#include <cmath>
#include <iostream>
#include <limits>

namespace {

using namespace sokoban;

bool sameFloat(float actual, float expected)
{
    // The packing is copies and multiplies, not accumulation: every value here
    // should be bit-for-bit what the arithmetic produces, so this is equality
    // with NaN handled, not a tolerance.
    if (std::isnan(expected)) {
        return std::isnan(actual);
    }
    return actual == expected;
}

bool sameVec4(Vec4 actual, Vec4 expected)
{
    return sameFloat(actual.x, expected.x) && sameFloat(actual.y, expected.y)
        && sameFloat(actual.z, expected.z) && sameFloat(actual.w, expected.w);
}

RenderFrameData::Lighting litScene()
{
    RenderFrameData::Lighting lighting {};
    lighting.sun.direction = Vec3 { 0.25f, -0.75f, 0.5f };
    lighting.sun.color = Vec3 { 1.0f, 0.5f, 0.25f };
    lighting.sun.intensity = 3.0f;
    lighting.ambient.color = Vec3 { 0.2f, 0.4f, 0.8f };
    lighting.ambient.intensity = 0.5f;
    lighting.shadows.enabled = true;
    lighting.shadows.opacity = 0.75f;
    lighting.shadows.bias = 0.002f;
    return lighting;
}

void testRadianceIsColourTimesIntensity()
{
    TEST("radianceIsColourTimesIntensity");
    const SunAmbientLanes lanes = sunAmbientLanes(litScene());

    // Sun radiance in xyz of its own lane.
    CHECK(sameFloat(lanes.sunRadianceAndAmbientBlue.x, 1.0f * 3.0f));
    CHECK(sameFloat(lanes.sunRadianceAndAmbientBlue.y, 0.5f * 3.0f));
    CHECK(sameFloat(lanes.sunRadianceAndAmbientBlue.z, 0.25f * 3.0f));

    // Ambient split one channel per lane, in this order. Getting the order
    // wrong tints the whole scene and nothing else complains.
    CHECK(sameFloat(lanes.ambientRed, 0.2f * 0.5f));
    CHECK(sameFloat(lanes.sunDirectionAndAmbientGreen.w, 0.4f * 0.5f));
    CHECK(sameFloat(lanes.sunRadianceAndAmbientBlue.w, 0.8f * 0.5f));
}

void testSunDirectionRidesInItsOwnLane()
{
    TEST("sunDirectionRidesInItsOwnLane");
    const SunAmbientLanes lanes = sunAmbientLanes(litScene());
    CHECK(sameFloat(lanes.sunDirectionAndAmbientGreen.x, 0.25f));
    CHECK(sameFloat(lanes.sunDirectionAndAmbientGreen.y, -0.75f));
    CHECK(sameFloat(lanes.sunDirectionAndAmbientGreen.z, 0.5f));
    // The direction is passed through, not normalised here. The shader
    // normalises it; doing it twice would be harmless but doing it here only
    // would hide an unnormalised frame from whoever reads the lane.
    RenderFrameData::Lighting unnormalised = litScene();
    unnormalised.sun.direction = Vec3 { 0.0f, -2.0f, 0.0f };
    const SunAmbientLanes raw = sunAmbientLanes(unnormalised);
    CHECK(sameFloat(raw.sunDirectionAndAmbientGreen.y, -2.0f));
}

void testZeroIntensityLeavesNoLight()
{
    TEST("zeroIntensityLeavesNoLight");
    RenderFrameData::Lighting dark = litScene();
    dark.sun.intensity = 0.0f;
    dark.ambient.intensity = 0.0f;
    const SunAmbientLanes lanes = sunAmbientLanes(dark);
    CHECK(sameFloat(lanes.ambientRed, 0.0f));
    CHECK(sameFloat(lanes.sunDirectionAndAmbientGreen.w, 0.0f));
    CHECK(sameFloat(lanes.sunRadianceAndAmbientBlue.w, 0.0f));
    CHECK(sameVec4(
        lanes.sunRadianceAndAmbientBlue, Vec4 { 0.0f, 0.0f, 0.0f, 0.0f }));
    // The direction survives an unlit frame; only the radiance goes to zero.
    CHECK(sameFloat(lanes.sunDirectionAndAmbientGreen.x, 0.25f));
}

void testDefaultLightingIsAWhiteSunAndNoAmbient()
{
    TEST("defaultLightingIsAWhiteSunAndNoAmbient");
    // A default-constructed Lighting is not an unlit frame: DirectionalLight
    // defaults to a full-intensity white sun along +Z, while AmbientLight
    // defaults to nothing. Worth pinning, because a caller that forgets to
    // fill this in gets a lit scene from the wrong direction rather than a
    // black one, and a black frame is far easier to notice.
    const SunAmbientLanes lanes = sunAmbientLanes(RenderFrameData::Lighting {});
    CHECK(sameFloat(lanes.ambientRed, 0.0f));
    CHECK(sameVec4(
        lanes.sunDirectionAndAmbientGreen, Vec4 { 0.0f, 0.0f, 1.0f, 0.0f }));
    CHECK(sameVec4(
        lanes.sunRadianceAndAmbientBlue, Vec4 { 1.0f, 1.0f, 1.0f, 0.0f }));
}

void testGridNeedsAllFourConditions()
{
    TEST("gridNeedsAllFourConditions");
    const Vec4 visible { 0.1f, 0.1f, 0.1f, 0.5f };
    const Vec2 cell { 1.0f, 1.0f };
    CHECK(sameFloat(gridLineWidthOrZero(visible, 0.02f, cell), 0.02f));

    // Each condition alone is enough to suppress the grid.
    CHECK(sameFloat(
        gridLineWidthOrZero(Vec4 { 0.1f, 0.1f, 0.1f, 0.0f }, 0.02f, cell),
        0.0f));
    CHECK(sameFloat(gridLineWidthOrZero(visible, 0.0f, cell), 0.0f));
    CHECK(sameFloat(
        gridLineWidthOrZero(visible, 0.02f, Vec2 { 0.0f, 1.0f }), 0.0f));
    CHECK(sameFloat(
        gridLineWidthOrZero(visible, 0.02f, Vec2 { 1.0f, 0.0f }), 0.0f));
}

void testGridRejectsNegatives()
{
    TEST("gridRejectsNegatives");
    // The conditions are strict greater-than, so a negative is refused rather
    // than passed through to become a shader artefact.
    const Vec2 cell { 1.0f, 1.0f };
    CHECK(sameFloat(
        gridLineWidthOrZero(Vec4 { 0.0f, 0.0f, 0.0f, -0.5f }, 0.02f, cell),
        0.0f));
    CHECK(sameFloat(
        gridLineWidthOrZero(Vec4 { 0.0f, 0.0f, 0.0f, 1.0f }, -0.02f, cell),
        0.0f));
    CHECK(sameFloat(
        gridLineWidthOrZero(
            Vec4 { 0.0f, 0.0f, 0.0f, 1.0f }, 0.02f, Vec2 { -1.0f, 1.0f }),
        0.0f));
}

void testAModelMarkerCanNeverProduceAGridLine()
{
    TEST("aModelMarkerCanNeverProduceAGridLine");
    // The one collision worth guarding. A model draw writes its scrolling
    // material's UV offset into materialOptions.y, which for a face is the grid
    // cell width - and the fragment shader's gridMask() reads that lane without
    // knowing which kind of draw produced it. What separates them is that
    // gridMask() checks the grid alpha first, and a model marks itself with a
    // negative one.
    //
    // This is the CPU end of the same predicate: whatever else a draw carrying
    // the marker puts in the other lanes, it gets no grid line. If that ever
    // stops holding, an animated model picks up a grid drawn across it.
    const Vec4 marker { 0.0f, 0.0f, 0.0f, modelDrawMarkerAlpha };
    CHECK(sameFloat(
        gridLineWidthOrZero(marker, 0.02f, Vec2 { 1.0f, 1.0f }), 0.0f));
    // Including with a scroll offset sitting in the lane the grid would read.
    CHECK(sameFloat(
        gridLineWidthOrZero(marker, 0.02f, Vec2 { 0.37f, 1.0f }), 0.0f));
    CHECK(sameFloat(
        faceShadowOptions(litScene(), marker, 0.02f, Vec2 { 1.0f, 1.0f }).w,
        0.0f));
    // And the marker really is the negative the shader's sign test expects.
    CHECK(modelDrawMarkerAlpha < 0.0f);
}

void testFaceShadowOptionsPacksInOrder()
{
    TEST("faceShadowOptionsPacksInOrder");
    const Vec4 options = faceShadowOptions(
        litScene(), Vec4 { 0.0f, 0.0f, 0.0f, 1.0f }, 0.02f, Vec2 { 1.0f, 1.0f });
    CHECK(sameVec4(options, Vec4 { 1.0f, 0.75f, 0.002f, 0.02f }));
}

void testShadowsOffIsAFlagNotAZeroOpacity()
{
    TEST("shadowsOffIsAFlagNotAZeroOpacity");
    RenderFrameData::Lighting off = litScene();
    off.shadows.enabled = false;
    const Vec4 options
        = faceShadowOptions(off, Vec4 {}, 0.0f, Vec2 { 1.0f, 1.0f });
    CHECK(sameFloat(options.x, 0.0f));
    // Opacity and bias are still carried. The shader reads x as the switch, so
    // zeroing the others here would only hide what the frame asked for.
    CHECK(sameFloat(options.y, 0.75f));
    CHECK(sameFloat(options.z, 0.002f));
}

void testShadowOpacityAndBiasAreClamped()
{
    TEST("shadowOpacityAndBiasAreClamped");
    RenderFrameData::Lighting wild = litScene();
    wild.shadows.opacity = 4.0f;
    wild.shadows.bias = -1.0f;
    const Vec4 high
        = faceShadowOptions(wild, Vec4 {}, 0.0f, Vec2 { 1.0f, 1.0f });
    CHECK(sameFloat(high.y, 1.0f));
    CHECK(sameFloat(high.z, 0.0f));

    wild.shadows.opacity = -2.0f;
    wild.shadows.bias = 0.5f;
    const Vec4 low
        = faceShadowOptions(wild, Vec4 {}, 0.0f, Vec2 { 1.0f, 1.0f });
    CHECK(sameFloat(low.y, 0.0f));
    // Bias is floored, not clamped above: a large bias is a tuning choice.
    CHECK(sameFloat(low.z, 0.5f));
}

void testFaceShadowOptionsCarriesTheGridDecision()
{
    TEST("faceShadowOptionsCarriesTheGridDecision");
    // w is the grid width, which is why the grid predicate lives next to the
    // shadow lane at all: they share a vec4.
    const RenderFrameData::Lighting lighting = litScene();
    CHECK(sameFloat(
        faceShadowOptions(lighting, Vec4 { 0.0f, 0.0f, 0.0f, 1.0f }, 0.02f,
            Vec2 { 1.0f, 1.0f })
            .w,
        0.02f));
    CHECK(sameFloat(
        faceShadowOptions(
            lighting, Vec4 {}, 0.02f, Vec2 { 1.0f, 1.0f })
            .w,
        0.0f));
}

void testQuadVerticesCarryTheSpaceFlag()
{
    TEST("quadVerticesCarryTheSpaceFlag");
    const std::array<Vec3, 4> corners {
        Vec3 { 0.0f, 1.0f, 2.0f },
        Vec3 { 3.0f, 4.0f, 5.0f },
        Vec3 { 6.0f, 7.0f, 8.0f },
        Vec3 { 9.0f, 10.0f, 11.0f },
    };

    const std::array<Vec4, 4> world = quadVertices(corners, worldSpaceQuad);
    // Corner order is the winding the shader's fixed index buffer expects, so
    // it has to survive the copy unchanged.
    for (std::size_t index = 0; index < corners.size(); ++index) {
        CHECK(sameFloat(world[index].x, corners[index].x));
        CHECK(sameFloat(world[index].y, corners[index].y));
        CHECK(sameFloat(world[index].z, corners[index].z));
        CHECK(sameFloat(world[index].w, worldSpaceQuad));
    }

    const std::array<Vec4, 4> clip = quadVertices(corners, clipSpaceQuad);
    for (const Vec4& vertex : clip) {
        CHECK(sameFloat(vertex.w, clipSpaceQuad));
    }
    // The two spaces are distinguishable, which is the whole point of the lane.
    CHECK(!sameFloat(worldSpaceQuad, clipSpaceQuad));
}

void testDegenerateValuesArePassedThroughUntouched()
{
    TEST("degenerateValuesArePassedThroughUntouched");
    // Nothing here sanitises geometry. If a NaN corner reaches the recorder the
    // bug is upstream, and silently substituting zero would bury it.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::array<Vec3, 4> corners {
        Vec3 { nan, 0.0f, 0.0f },
        Vec3 {},
        Vec3 {},
        Vec3 {},
    };
    const std::array<Vec4, 4> packed = quadVertices(corners, worldSpaceQuad);
    CHECK(std::isnan(packed[0].x));
    CHECK(sameFloat(packed[0].w, worldSpaceQuad));
}

void testPointShadowBatchCapacityKeepsTheOrdinaryDrawReserve()
{
    TEST("pointShadowBatchCapacityKeepsTheOrdinaryDrawReserve");
    CHECK(pointShadowBatchFitsDrawInstances(12'000, 65'535, 4'000));
    CHECK(pointShadowBatchFitsDrawInstances(12'000, 16'000, 4'000));
    CHECK(!pointShadowBatchFitsDrawInstances(12'001, 16'000, 4'000));
    CHECK(!pointShadowBatchFitsDrawInstances(16'001, 16'000, 0));

    // The comparison is subtraction-based: an impossible caller count cannot
    // wrap around with its reserve and appear to fit.
    CHECK(!pointShadowBatchFitsDrawInstances(
        std::numeric_limits<uint64_t>::max(), 65'535, 1));
}

void testInstancedDrawsStopAtTheLastRealDrawInstance()
{
    TEST("instancedDrawsStopAtTheLastRealDrawInstance");
    // Room for the whole run: one draw covers all of it.
    CHECK(contiguousDrawInstances(4, 65'535) == 4);
    CHECK(contiguousDrawInstances(4, 4) == 4);
    // The buffer runs out inside the run. Entries past the last real one are
    // the discard slot, which is not consecutive with them, so the draw may
    // cover only the entries that were really handed out.
    CHECK(contiguousDrawInstances(4, 2) == 2);
    // Already exhausted: nothing may be drawn as an instanced run.
    CHECK(contiguousDrawInstances(4, 0) == 0);
    CHECK(contiguousDrawInstances(0, 100) == 0);
    // A count wider than the entry index type cannot wrap into a small draw.
    CHECK(contiguousDrawInstances(
              std::numeric_limits<uint64_t>::max(), drawInstanceDiscardSlot) ==
        drawInstanceDiscardSlot);
    // No run can reach the discard slot or anything behind it.
    static_assert(contiguousDrawInstances(
                      maxDrawInstancesPerFrame, drawInstanceDiscardSlot) <
        maxDrawInstancesPerFrame);
}

void testFourLayerTextureHandlesRemainExact()
{
    TEST("fourLayerTextureHandlesRemainExact");
    for (const uint32_t low : { 0U, 1U, 1024U, groundTextureHandleMask }) {
        for (const uint32_t high : { 0U, 1U, 1024U, groundTextureHandleMask }) {
            const float packed = packGroundTextureHandles(RenderTexture { low }, RenderTexture { high });
            const uint32_t restored = static_cast<uint32_t>(packed);
            CHECK((restored & groundTextureHandleMask) == low);
            CHECK((restored >> groundTextureHandleBits) == high);
        }
    }
    bool rejected = false;
    try {
        (void)packGroundTextureHandles(RenderTexture { groundTextureHandleMask + 1 }, noTexture);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    CHECK(rejected);
}

} // namespace

// A cloud light with every field set to something distinct, under the
// game's own sun.
RenderFrameData::Lighting cloudLitScene()
{
    RenderFrameData::Lighting lighting;
    lighting.sun.direction = { -0.42f, -0.67f, 0.62f };
    lighting.cloudLight = {
        .enabled = true,
        .surfaceStrength = 0.3f,
        .mediumStrength = 0.85f,
        .mediumGain = 1.35f,
        .mediumOpenSky = 0.4f,
    };
    return lighting;
}

bool closeTo(float actual, float expected, float tolerance = 0.0005f)
{
    return std::abs(actual - expected) <= tolerance;
}

void testWindLanesCarryTheGustAsPhase()
{
    RenderFrameData::Lighting lighting;
    // Off, and on without strength: nothing for the shader to do.
    lighting.wind = { .enabled = false, .swayAmplitude = 0.06f };
    CHECK(sameFloat(windLanes(lighting, 5.0f).sway.x, 0.0f));
    lighting.wind = { .enabled = true, .swayAmplitude = 0.0f };
    CHECK(sameFloat(windLanes(lighting, 5.0f).sway.x, 0.0f));

    lighting.wind = {
        .enabled = true,
        .direction = { 3.0f, 4.0f },
        .swayAmplitude = 0.06f,
        .gustLength = 4.0f,
        .gustSpeed = 2.0f,
        .flutter = 0.25f,
    };
    const WindLanes lanes = windLanes(lighting, 12.5f);
    // The direction arrives as a unit vector, with the clock beside it.
    CHECK(closeTo(lanes.directionAndTime.x, 0.6f));
    CHECK(closeTo(lanes.directionAndTime.y, 0.8f));
    CHECK(sameFloat(lanes.directionAndTime.z, 12.5f));
    CHECK(sameFloat(lanes.sway.x, 0.06f));
    // One gust every four units is a quarter turn per unit, and at two
    // units a second it passes a blade every two seconds.
    constexpr float twoPi = 6.28318530718f;
    CHECK(closeTo(lanes.sway.y, twoPi / 4.0f));
    CHECK(closeTo(lanes.sway.z, twoPi / 2.0f));
    CHECK(sameFloat(lanes.sway.w, 0.25f));

    // A direction of no length still blows somewhere, and a clock that is
    // not a number does not reach the shader.
    lighting.wind.direction = {};
    const WindLanes lost = windLanes(lighting, std::nanf(""));
    CHECK(closeTo(lost.directionAndTime.x, 1.0f));
    CHECK(sameFloat(lost.directionAndTime.z, 0.0f));
}

void testGroundSeamLanesAreZeroForAPlainGrid()
{
    // A frame that sets only its lines asks for no seams, and the width is
    // the lane the shader tests.
    RenderFrameData::GridOverlay grid {
        .color = { 0.1f, 0.12f, 0.14f, 0.78f },
        .width = 2.0f,
    };
    const GroundSeamLanes plain = groundSeamLanes(grid);
    CHECK(sameFloat(plain.shape.x, 0.0f));
    CHECK(sameFloat(plain.tint.x, 0.0f));
    // Off, and on without a width: the same.
    grid.seams = { .enabled = false, .width = 0.03f, .wobble = 0.07f };
    CHECK(sameFloat(groundSeamLanes(grid).shape.x, 0.0f));
    CHECK(sameFloat(groundSeamLanes(grid).shape.y, 0.0f));
    grid.seams = { .enabled = true, .width = 0.0f, .wobble = 0.07f };
    CHECK(sameFloat(groundSeamLanes(grid).shape.y, 0.0f));
    grid.seams = { .enabled = true, .width = std::nanf(""), .wobble = 0.07f };
    CHECK(sameFloat(groundSeamLanes(grid).shape.x, 0.0f));
    CHECK(sameFloat(groundSeamLanes(grid).shape.y, 0.0f));
}

void testGroundSeamLanesPackInOrder()
{
    RenderFrameData::GridOverlay grid;
    grid.seams = {
        .enabled = true,
        .width = 0.03f,
        .wobble = 0.07f,
        .softness = 0.12f,
        .tint = { 0.66f, 0.6f, 0.56f },
        .wornEdge = 0.125f,
    };
    const GroundSeamLanes lanes = groundSeamLanes(grid);
    CHECK(sameFloat(lanes.shape.x, 0.03f));
    CHECK(sameFloat(lanes.shape.y, 0.07f));
    CHECK(sameFloat(lanes.shape.z, 0.12f));
    CHECK(sameFloat(lanes.shape.w, 0.0f));
    CHECK(sameFloat(lanes.tint.x, 0.66f));
    CHECK(sameFloat(lanes.tint.y, 0.6f));
    CHECK(sameFloat(lanes.tint.z, 0.56f));
    CHECK(sameFloat(lanes.tint.w, 0.125f));

    // A border stays between the middles of its two cells, a crevice
    // narrower than a stone, and the tint only ever darkens.
    grid.seams.width = 9.0f;
    grid.seams.wobble = 3.0f;
    grid.seams.wornEdge = -1.0f;
    grid.seams.tint = { 2.0f, -1.0f, std::nanf("") };
    grid.seams.softness = std::nanf("");
    const GroundSeamLanes clamped = groundSeamLanes(grid);
    CHECK(sameFloat(clamped.shape.x, 0.25f));
    CHECK(sameFloat(clamped.shape.y, 0.25f));
    CHECK(sameFloat(clamped.shape.z, 0.0f));
    CHECK(sameFloat(clamped.tint.w, 0.0f));
    CHECK(sameFloat(clamped.tint.x, 1.0f));
    CHECK(sameFloat(clamped.tint.y, 0.0f));
    // A colour that is no number leaves the ground its own.
    CHECK(sameFloat(clamped.tint.z, 1.0f));
}

void testBloomMixKeepsEachScaleAtItsOwnIntensity()
{
    // The tonemap multiplies by the total and the skirt pass by the shares,
    // so the two products are the two intensities again.
    const BloomMix both = bloomMix(0.18f, 0.45f);
    CHECK(both.drawsWide());
    CHECK(closeTo(both.total, 0.63f));
    CHECK(closeTo(both.total * both.coreShare, 0.18f));
    CHECK(closeTo(both.total * both.wideShare, 0.45f));

    // No skirt: the core stands alone and nothing extra is drawn.
    const BloomMix coreOnly = bloomMix(0.18f, 0.0f);
    CHECK(!coreOnly.drawsWide());
    CHECK(sameFloat(coreOnly.total, 0.18f));
    CHECK(sameFloat(coreOnly.coreShare, 1.0f));

    // A skirt without a core is still a bloom.
    const BloomMix skirtOnly = bloomMix(0.0f, 0.5f);
    CHECK(skirtOnly.drawsWide());
    CHECK(sameFloat(skirtOnly.coreShare, 0.0f));
    CHECK(sameFloat(skirtOnly.wideShare, 1.0f));

    // Negative settings count as none.
    CHECK(!bloomMix(-1.0f, -1.0f).drawsWide());
    CHECK(sameFloat(bloomMix(-1.0f, -1.0f).total, 0.0f));
}

// A map over a twelve by eight board, with air on every side of it.
constexpr CloudLightMapArea boardMap {
    .minimum = { -20.0f, -30.0f },
    .maximum = { 44.0f, 34.0f },
};

// Where the game's camera stands for such a board.
constexpr Vec3 boardEye { 6.0f, 17.2f, 22.9f };

void testCloudLightOffIsAllZeroStrength()
{
    TEST("cloudLightOffIsAllZeroStrength");
    // The shaders decide whether to read the map at all from this number
    // and from each medium's own strength.
    RenderFrameData::Lighting lighting = cloudLitScene();
    lighting.cloudLight.enabled = false;
    const CloudLightLanes lanes = cloudLightLanes(lighting, 12.0f, boardMap);
    CHECK(sameFloat(lanes.strength.x, 0.0f));
    CHECK(sameFloat(lanes.strength.y, 0.0f));
    CHECK(sameFloat(cloudLightMedium(lighting, false).strength, 0.0f));
    CHECK(sameFloat(cloudLightMedium(lighting, true).strength, 0.0f));
    // The CPU twin has an open sun then, as the shaders do.
    CHECK(sameFloat(cloudLightGap(lanes, boardEye, { 6.0f, 4.0f }), 1.0f));
    // A default frame has none either.
    const RenderFrameData::Lighting none;
    CHECK(sameFloat(cloudLightLanes(none, 0.0f, {}).strength.x, 0.0f));
    CHECK(sameFloat(cloudLightMedium(none, false).strength, 0.0f));
}

void testCloudLightLanesPackInOrder()
{
    TEST("cloudLightLanesPackInOrder");
    const RenderFrameData::Lighting lighting = cloudLitScene();
    const CloudLightLanes lanes = cloudLightLanes(lighting, 10.0f, boardMap);
    // The clock the clouds drift by, and the rectangle the map covers as
    // a corner and one over a size.
    CHECK(sameFloat(lanes.projection.z, 10.0f));
    CHECK(sameFloat(lanes.mapArea.x, -20.0f));
    CHECK(sameFloat(lanes.mapArea.y, -30.0f));
    CHECK(closeTo(lanes.mapArea.z, 1.0f / 64.0f));
    CHECK(closeTo(lanes.mapArea.w, 1.0f / 64.0f));
    CHECK(sameFloat(lanes.strength.x, 0.3f));
    // What the air keeps of a gap's light far from any cloud.
    CHECK(sameFloat(lanes.strength.y, 0.4f));

    // The air takes its own strength and gain. A medium that reads as a
    // surface takes the surfaces' strength and the mark that tells the
    // shader to treat it as one, which no real gain can be mistaken for.
    const CloudLightMedium air = cloudLightMedium(lighting, false);
    CHECK(sameFloat(air.strength, 0.85f));
    CHECK(sameFloat(air.gain, 1.35f));
    CHECK(air.gain >= 1.0f);
    const CloudLightMedium solid = cloudLightMedium(lighting, true);
    CHECK(sameFloat(solid.strength, 0.3f));
    CHECK(sameFloat(solid.gain, cloudLightGainOfASurface));
    CHECK(cloudLightGainOfASurface < 1.0f);
}

void testCloudLightIsConstantAlongASunRay()
{
    TEST("cloudLightIsConstantAlongASunRay");
    // The whole point of the projection: a shaft in the air and the pool of
    // light under it are one piece, because every point on a sun ray reads
    // the map at the same place.
    const RenderFrameData::Lighting lighting = cloudLitScene();
    const CloudLightLanes lanes = cloudLightLanes(lighting, 7.0f, boardMap);
    const Vec3 sun = lighting.sun.direction;
    const Vec3 points[] {
        { 0.0f, 0.0f, 0.0f },
        { 3.5f, -2.25f, 1.0f },
        { -8.0f, 11.0f, -6.5f },
    };
    for (const Vec3 point : points) {
        const Vec2 here = cloudLightCoordinate(lanes, point);
        for (const float distance : { -9.0f, 0.5f, 4.0f, 30.0f }) {
            const Vec3 along {
                point.x + sun.x * distance,
                point.y + sun.y * distance,
                point.z + sun.z * distance,
            };
            const Vec2 there = cloudLightCoordinate(lanes, along);
            CHECK(closeTo(there.x, here.x) && closeTo(there.y, here.y));
            CHECK(closeTo(
                cloudLightGap(lanes, boardEye, there),
                cloudLightGap(lanes, boardEye, here)));
        }
    }
    // A point at height zero reads the map where it stands, whatever the
    // time: the clouds drift inside the map, not the map under the board.
    const Vec2 ground = cloudLightCoordinate(lanes, { 5.0f, 2.0f, 0.0f });
    CHECK(closeTo(ground.x, 5.0f));
    CHECK(closeTo(ground.y, 2.0f));

    // A sun that was never normalized, and a frame with none, behave as the
    // lit shaders treat them: the direction alone counts, and the fallback
    // is straight overhead.
    RenderFrameData::Lighting scaled = lighting;
    scaled.sun.direction = { -4.2f, -6.7f, 6.2f };
    const CloudLightLanes scaledLanes =
        cloudLightLanes(scaled, 7.0f, boardMap);
    CHECK(closeTo(scaledLanes.projection.x, lanes.projection.x));
    CHECK(closeTo(scaledLanes.projection.y, lanes.projection.y));
    RenderFrameData::Lighting overhead = lighting;
    overhead.sun.direction = {};
    const CloudLightLanes overheadLanes =
        cloudLightLanes(overhead, 0.0f, boardMap);
    CHECK(sameFloat(overheadLanes.projection.x, 0.0f));
    CHECK(sameFloat(overheadLanes.projection.y, 0.0f));
}

void testALowSunDoesNotSmearTheCloudLight()
{
    TEST("aLowSunDoesNotSmearTheCloudLight");
    // On the horizon the projection would be unbounded. It is held to the
    // slope of a sun at lowestCloudLightSunHeight instead.
    RenderFrameData::Lighting lighting = cloudLitScene();
    lighting.sun.direction = { 1.0f, 0.0f, 0.0f };
    const CloudLightLanes lanes = cloudLightLanes(lighting, 0.0f, boardMap);
    CHECK(closeTo(lanes.projection.x, -1.0f / lowestCloudLightSunHeight));
    CHECK(sameFloat(lanes.projection.y, 0.0f));
}

void testTheCloudLightIsTheSkyTheCameraSees()
{
    TEST("theCloudLightIsTheSkyTheCameraSees");
    // What the map holds for a place on height zero is what the sky leaves
    // of its own background along the camera's line of sight through that
    // place: the same function, asked about the same ray. That is the whole
    // of the connection between the light and the clouds on screen.
    const RenderFrameData::Lighting lighting = cloudLitScene();
    const CloudLightLanes lanes = cloudLightLanes(lighting, 40.0f, boardMap);
    std::size_t open = 0;
    std::size_t clouded = 0;
    constexpr std::size_t samples = 1600;
    for (std::size_t index = 0; index < samples; ++index) {
        // Inside the map, clear of its faded border.
        const Vec2 place {
            -12.0f + static_cast<float>(index % 40) * 1.2f,
            -22.0f + static_cast<float>(index / 40) * 1.2f,
        };
        Vec3 ray {
            place.x - boardEye.x, place.y - boardEye.y, -boardEye.z };
        const float length =
            std::sqrt(ray.x * ray.x + ray.y * ray.y + ray.z * ray.z);
        ray = { ray.x / length, ray.y / length, ray.z / length };
        const float sky = skyClouds::opening(boardEye, ray, 40.0f, 0.0f);
        const float gap = cloudLightGap(lanes, boardEye, place);
        CHECK(closeTo(gap, sky, 1.0e-5f));
        CHECK(gap >= 0.0f && gap <= 1.0f);
        open += gap > 0.99f ? 1 : 0;
        clouded += gap < 0.6f ? 1 : 0;
    }
    // Broken cloud: a good part of the sky open and a good part not.
    CHECK(open > samples / 8);
    CHECK(clouded > samples / 8);

    // The camera is part of the answer: seen from somewhere else, other
    // clouds stand behind the same place.
    std::size_t moved = 0;
    for (std::size_t index = 0; index < 200; ++index) {
        const Vec2 place {
            -10.0f + static_cast<float>(index % 20) * 2.0f,
            -20.0f + static_cast<float>(index / 20) * 4.0f,
        };
        const float here = cloudLightGap(lanes, boardEye, place);
        const float there = cloudLightGap(
            lanes, { boardEye.x + 9.0f, boardEye.y, boardEye.z }, place);
        moved += std::abs(here - there) > 0.2f ? 1 : 0;
    }
    CHECK(moved > 20);
}

void testTheCloudLightMapEndsInAnOpenSun()
{
    TEST("theCloudLightMapEndsInAnOpenSun");
    const RenderFrameData::Lighting lighting = cloudLitScene();
    const CloudLightLanes lanes = cloudLightLanes(lighting, 40.0f, boardMap);
    // Beyond the map, and on its very edge, nothing is dimmed, so nothing
    // out there is streaked with the map's last texel.
    for (const Vec2 outside : { Vec2 { -21.0f, 0.0f }, Vec2 { 45.0f, 0.0f },
             Vec2 { 6.0f, -31.0f }, Vec2 { 6.0f, 35.0f },
             Vec2 { -20.0f, 2.0f }, Vec2 { 500.0f, -700.0f } }) {
        CHECK(sameFloat(cloudLightGap(lanes, boardEye, outside), 1.0f));
    }
    // Across the border a cloud fades in. Find one under the border and
    // one well inside, and check the first is thinner than the map says.
    bool faded = false;
    for (float y = -22.0f; y < 26.0f && !faded; y += 0.37f) {
        // Half way through the border on the low-x side.
        const Vec2 place {
            boardMap.minimum.x + 64.0f * cloudLightMapBorder * 0.5f, y };
        const float held = cloudLightOpening(lanes, boardEye, place);
        if (held < 0.7f) {
            const float read = cloudLightGap(lanes, boardEye, place);
            CHECK(read > held);
            CHECK(closeTo(read, 1.0f + (held - 1.0f) * 0.5f));
            faded = true;
        }
    }
    CHECK(faded);
}

void testTheCloudLightMapCoversWhatAsks()
{
    TEST("theCloudLightMapCoversWhatAsks");
    // Everything that reads the map has to land inside the part of it that
    // is not faded: the board from its floor to over its top, and the mist
    // around and under it.
    RenderFrameData::Lighting lighting = cloudLitScene();
    lighting.islandMist.enabled = true;
    lighting.islandMist.topHeight = 0.0f;
    lighting.islandMist.depth = 10.0f;
    lighting.islandMist.reach = 8.0f;
    const Vec2 boardMinimum { 0.0f, 0.0f };
    const Vec2 boardMaximum { 12.0f, 8.0f };
    const float levelTop = 3.0f;
    const CloudLightMapArea area =
        cloudLightMapArea(lighting, boardMinimum, boardMaximum, levelTop);
    const CloudLightLanes lanes = cloudLightLanes(lighting, 0.0f, area);
    const auto unfaded = [&](Vec3 point) {
        const Vec2 at = cloudLightCoordinate(lanes, point);
        const Vec2 uv {
            (at.x - lanes.mapArea.x) * lanes.mapArea.z,
            (at.y - lanes.mapArea.y) * lanes.mapArea.w,
        };
        const float edge = cloudLightMapBorder - 1.0e-4f;
        return uv.x >= edge && uv.x <= 1.0f - edge &&
            uv.y >= edge && uv.y <= 1.0f - edge;
    };
    for (const float x : { boardMinimum.x, boardMaximum.x }) {
        for (const float y : { boardMinimum.y, boardMaximum.y }) {
            CHECK(unfaded({ x, y, 0.0f }));
            CHECK(unfaded({ x, y, levelTop + cloudLightMapHeadroom }));
        }
    }
    for (const float x : { boardMinimum.x - 8.0f, boardMaximum.x + 8.0f }) {
        for (const float y : { boardMinimum.y - 8.0f, boardMaximum.y + 8.0f }) {
            CHECK(unfaded({ x, y, 0.0f }));
            CHECK(unfaded({ x, y, -10.0f }));
        }
    }
    // Without mist there is no air below to cover, and the map is smaller
    // and so finer over the board.
    lighting.islandMist.enabled = false;
    const CloudLightMapArea bare =
        cloudLightMapArea(lighting, boardMinimum, boardMaximum, levelTop);
    CHECK(bare.maximum.x - bare.minimum.x < area.maximum.x - area.minimum.x);
    CHECK(bare.maximum.y - bare.minimum.y < area.maximum.y - area.minimum.y);
    // A level with no size still gets a rectangle the lanes can divide by.
    const CloudLightLanes empty = cloudLightLanes(
        lighting, 0.0f, cloudLightMapArea(lighting, {}, {}, 0.0f));
    CHECK(std::isfinite(empty.mapArea.z) && empty.mapArea.z > 0.0f);
    CHECK(std::isfinite(empty.mapArea.w) && empty.mapArea.w > 0.0f);
}

void testACloudLightNeedsASkyToDrawItsClouds()
{
    TEST("aCloudLightNeedsASkyToDrawItsClouds");
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.skyCloudsEnabled = true;
    frame.lighting = cloudLitScene();
    CHECK(cloudLightDrawsClouds(frame));
    // The light is cut by the clouds the sky draws. A frame that draws no
    // sky, a flat board and a frame with the light off have an open sun.
    frame.skyCloudsEnabled = false;
    CHECK(!cloudLightDrawsClouds(frame));
    frame.skyCloudsEnabled = true;
    frame.viewMode = RenderViewMode::TopDown2D;
    CHECK(!cloudLightDrawsClouds(frame));
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.lighting.cloudLight.enabled = false;
    CHECK(!cloudLightDrawsClouds(frame));
}

int main()
{
    testRadianceIsColourTimesIntensity();
    testSunDirectionRidesInItsOwnLane();
    testZeroIntensityLeavesNoLight();
    testDefaultLightingIsAWhiteSunAndNoAmbient();

    testGridNeedsAllFourConditions();
    testGridRejectsNegatives();
    testAModelMarkerCanNeverProduceAGridLine();

    testFaceShadowOptionsPacksInOrder();
    testShadowsOffIsAFlagNotAZeroOpacity();
    testShadowOpacityAndBiasAreClamped();
    testFaceShadowOptionsCarriesTheGridDecision();

    testQuadVerticesCarryTheSpaceFlag();
    testDegenerateValuesArePassedThroughUntouched();
    testPointShadowBatchCapacityKeepsTheOrdinaryDrawReserve();
    testInstancedDrawsStopAtTheLastRealDrawInstance();
    testFourLayerTextureHandlesRemainExact();

    testWindLanesCarryTheGustAsPhase();
    testGroundSeamLanesAreZeroForAPlainGrid();
    testGroundSeamLanesPackInOrder();
    testBloomMixKeepsEachScaleAtItsOwnIntensity();
    testCloudLightOffIsAllZeroStrength();
    testCloudLightLanesPackInOrder();
    testCloudLightIsConstantAlongASunRay();
    testALowSunDoesNotSmearTheCloudLight();
    testTheCloudLightIsTheSkyTheCameraSees();
    testTheCloudLightMapEndsInAnOpenSun();
    testTheCloudLightMapCoversWhatAsks();
    testACloudLightNeedsASkyToDrawItsClouds();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "scene_draw_lanes: " << checks << " checks passed\n";
    return 0;
}
