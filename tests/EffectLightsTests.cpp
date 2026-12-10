// The lights the glowing things of a frame throw: which things, where, how
// bright, and which of them keep a light when a frame has too few.
//
// The frames here are filled by the code that draws the things in the game,
// appendGateEffect and appendPortalVisual, and with flame volumes as the
// turrets append them, so that a change to how one of them is drawn that
// hides it from appendEffectLights fails here. The setup is this file's own,
// so retuning EffectLightConfig.hpp does not move it.

#include "TestHarness.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/EffectLightConfig.hpp"
#include "engine/EffectLights.hpp"
#include "engine/GateEffect.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>

namespace {

using namespace sokoban;

constexpr EffectLightSetup setup {
    .limit = 8,
    .flameColor = { 1.0f, 0.5f, 0.2f },
    .flameIntensity = 2.0f,
    .flameRange = 3.0f,
    .flameFlicker = 0.2f,
    .portalIntensity = 1.5f,
    .portalRange = 2.5f,
    .gateIntensity = 0.8f,
    .gateRange = 2.0f,
};

bool near(float actual, float expected, float tolerance = 1.0e-4f)
{
    return std::abs(actual - expected) <= tolerance;
}

bool nearPoint(Vec3 actual, Vec3 expected, float tolerance = 1.0e-4f)
{
    return near(actual.x, expected.x, tolerance) &&
        near(actual.y, expected.y, tolerance) &&
        near(actual.z, expected.z, tolerance);
}

// A board of twelve by eight tiles seen in 3D, with nothing on it.
RenderFrameData board()
{
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 12;
    frame.boardHeight = 8;
    frame.boardDepth = 2;
    return frame;
}

const AssetManifest& manifest()
{
    static const AssetManifest empty;
    return empty;
}

void gate(RenderFrameData& frame, GridPosition3 cell, Vec3 color,
    float opacity = 1.0f, bool enemy = false)
{
    appendGateEffect(frame,
        Puzzle::Gate { .cell = cell, .color = color, .enemyGate = enemy },
        manifest(), opacity, 0.0f);
}

void portal(RenderFrameData& frame, GridPosition3 cell, TileType type, Vec4 color)
{
    RenderFrameData::Tile tile;
    tile.cell = cell;
    tile.position = { static_cast<float>(cell.x), static_cast<float>(cell.y) };
    tile.baseElevation = static_cast<float>(cell.z);
    tile.color = color;
    renderFrameParts::appendPortalVisual(frame, tile, type, 0.0f, {});
}

void flame(RenderFrameData& frame, Vec3 start, Vec3 end, float alpha = 1.0f,
    float age = 1.0f, float seed = 3.0f)
{
    frame.flameVolumes.push_back({
        .start = start,
        .end = end,
        .flow = { .timeSeconds = age, .seed = seed },
        .color = { 1.0f, 1.0f, 1.0f, alpha },
    });
}

std::span<const RenderFrameData::PointLight> lights(const RenderFrameData& frame)
{
    return { frame.lighting.pointLights.data(), frame.lighting.pointLightCount };
}

void testNothingGlowsNothingLights()
{
    TEST("nothingGlowsNothingLights");
    RenderFrameData frame = board();
    frame.tiles.push_back({ .cell = { 1, 1, 0 }, .position = { 1.0f, 1.0f } });
    CHECK(appendEffectLights(frame, setup) == 0);
    CHECK(frame.lighting.pointLightCount == 0);

    // Nor do the glowing things with no light to give them, in a flat view,
    // or with the session's switch off.
    gate(frame, { 2, 2, 1 }, { 0.2f, 0.8f, 1.0f });
    EffectLightSetup none = setup;
    none.limit = 0;
    CHECK(appendEffectLights(frame, none) == 0);
    frame.viewMode = RenderViewMode::TopDown2D;
    CHECK(appendEffectLights(frame, setup) == 0);
    frame.viewMode = RenderViewMode::Isometric3D;
    PresentationSettings settings;
    settings.lighting.effectLightsEnabled = false;
    CHECK(appendEffectLights(frame, settings) == 0);
    CHECK(frame.lighting.pointLightCount == 0);
    settings.lighting.effectLightsEnabled = true;
    CHECK(appendEffectLights(frame, settings) == 1);
    CHECK(frame.lighting.pointLightCount == 1);
    CHECK(near(lights(frame)[0].range, config::effectLightGateRange));
}

void testAFlameLightsFromItsMiddle()
{
    TEST("aFlameLightsFromItsMiddle");
    RenderFrameData frame = board();
    flame(frame, { 2.5f, 3.5f, 1.6f }, { 5.5f, 3.5f, 1.6f });
    CHECK(appendEffectLights(frame, setup) == 1);
    const RenderFrameData::PointLight& light = lights(frame)[0];
    CHECK(nearPoint(light.position, { 4.0f, 3.5f, 1.6f }));
    CHECK(nearPoint(light.color, setup.flameColor));
    // One light stands for the whole jet, so a longer jet reaches further.
    CHECK(near(light.range, setup.flameRange + 3.0f / 3.0f));
    // It flickers below its full strength, never above and never far.
    CHECK(light.intensity <= setup.flameIntensity);
    CHECK(light.intensity >= setup.flameIntensity * (1.0f - setup.flameFlicker) - 1.0e-4f);
    // The glowing things cast no shadows: a shadowed point light takes the
    // ground off its chunks.
    CHECK(!light.castsShadows);

    // It does flicker, and a fire fading out or still short of a tile
    // lights less.
    float lowest = light.intensity;
    float highest = light.intensity;
    for (int step = 1; step < 200; ++step) {
        RenderFrameData later = board();
        flame(later, { 2.5f, 3.5f, 1.6f }, { 5.5f, 3.5f, 1.6f }, 1.0f,
            1.0f + static_cast<float>(step) * 0.016f);
        CHECK(appendEffectLights(later, setup) == 1);
        lowest = std::min(lowest, lights(later)[0].intensity);
        highest = std::max(highest, lights(later)[0].intensity);
    }
    CHECK(highest - lowest > setup.flameIntensity * setup.flameFlicker * 0.5f);
    CHECK(highest <= setup.flameIntensity);

    RenderFrameData fading = board();
    flame(fading, { 2.5f, 3.5f, 1.6f }, { 5.5f, 3.5f, 1.6f }, 0.5f);
    CHECK(appendEffectLights(fading, setup) == 1);
    CHECK(near(lights(fading)[0].intensity, light.intensity * 0.5f));
    RenderFrameData growing = board();
    flame(growing, { 2.5f, 3.5f, 1.6f }, { 2.9f, 3.5f, 1.6f });
    CHECK(appendEffectLights(growing, setup) == 1);
    CHECK(near(lights(growing)[0].intensity, light.intensity * 0.4f, 1.0e-3f));

    // A long jet has two lights, since one in the middle would leave both
    // ends dark: the first toward where the fire lands, the second toward
    // the nozzle, each reaching for half the jet.
    RenderFrameData jet = board();
    flame(jet, { 1.5f, 3.5f, 1.6f }, { 9.5f, 3.5f, 1.6f });
    CHECK(appendEffectLights(jet, setup) == 2);
    const Vec3 towardTheWall { 1.5f + 8.0f * 0.68f, 3.5f, 1.6f };
    const Vec3 towardTheNozzle { 1.5f + 8.0f * 0.22f, 3.5f, 1.6f };
    CHECK(nearPoint(lights(jet)[0].position, towardTheWall));
    CHECK(nearPoint(lights(jet)[1].position, towardTheNozzle));
    CHECK(near(lights(jet)[0].range, setup.flameRange + 4.0f / 3.0f));
    CHECK(near(lights(jet)[1].intensity, lights(jet)[0].intensity));

    // Between a short jet and a long one the one light becomes two by
    // degrees: as a jet grows a hundredth of a tile at a time, neither
    // light moves or brightens by more than a little.
    Vec3 firstPlace {};
    float firstRange = 0.0f;
    float secondIntensity = 0.0f;
    for (int step = 0; step <= 300; ++step) {
        const float length = 2.5f + static_cast<float>(step) * 0.01f;
        RenderFrameData longer = board();
        flame(longer, { 1.5f, 3.5f, 1.6f }, { 1.5f + length, 3.5f, 1.6f });
        const uint32_t count = appendEffectLights(longer, setup);
        CHECK(count == 1 || length > 3.0f);
        CHECK(count == 2 || length < 3.2f);
        const RenderFrameData::PointLight& first = lights(longer)[0];
        const float second = count > 1 ? lights(longer)[1].intensity : 0.0f;
        if (step > 0) {
            CHECK(std::abs(first.position.x - firstPlace.x) < 0.03f);
            CHECK(std::abs(first.range - firstRange) < 0.02f);
            CHECK(std::abs(second - secondIntensity) < 0.05f * setup.flameIntensity);
        }
        CHECK(near(first.intensity, lights(jet)[0].intensity));
        firstPlace = first.position;
        firstRange = first.range;
        secondIntensity = second;
    }

    // A jet through a portal is two stretches of fire in two places, and
    // lights both.
    RenderFrameData split = board();
    flame(split, { 1.5f, 1.5f, 1.6f }, { 3.5f, 1.5f, 1.6f });
    flame(split, { 8.5f, 6.5f, 1.6f }, { 8.5f, 4.5f, 1.6f });
    CHECK(appendEffectLights(split, setup) == 2);
}

void testAPortalLightsFromInsideItsDoorway()
{
    TEST("aPortalLightsFromInsideItsDoorway");
    struct Case {
        TileType type;
        Vec3 expected;
    };
    // The doorway stands on the cell's edge, a little inside it, and the
    // light stands in the beam, toward the middle of the cell.
    const float inset = 0.5f - 0.018f - 0.45f;
    for (const Case& facing : {
             Case { TileType::PortalNorth, { 3.5f, 4.5f - inset, 1.8f } },
             Case { TileType::PortalEast, { 3.5f + inset, 4.5f, 1.8f } },
             Case { TileType::PortalSouth, { 3.5f, 4.5f + inset, 1.8f } },
             Case { TileType::PortalWest, { 3.5f - inset, 4.5f, 1.8f } } }) {
        RenderFrameData frame = board();
        portal(frame, { 3, 4, 1 }, facing.type, { 0.2f, 0.7f, 1.0f, 0.8f });
        CHECK(appendEffectLights(frame, setup) == 1);
        if (frame.lighting.pointLightCount != 1) {
            continue;
        }
        const RenderFrameData::PointLight& light = lights(frame)[0];
        CHECK(nearPoint(light.position, facing.expected));
        // Its link colour at full strength, as bright as the portal is
        // opaque.
        CHECK(nearPoint(light.color, { 0.2f, 0.7f, 1.0f }));
        CHECK(near(light.intensity, setup.portalIntensity * 0.8f));
        CHECK(near(light.range, setup.portalRange));
        CHECK(!light.castsShadows);
    }
    // A dark link colour still gives a light of its hue.
    RenderFrameData dim = board();
    portal(dim, { 3, 4, 1 }, TileType::PortalEast, { 0.32f, 0.15f, 0.5f, 1.0f });
    CHECK(appendEffectLights(dim, setup) == 1);
    CHECK(nearPoint(lights(dim)[0].color, { 0.64f, 0.3f, 1.0f }));
}

void testAGateLightsFromItsCellAndARowAsOne()
{
    TEST("aGateLightsFromItsCellAndARowAsOne");
    const Vec3 cyan { 0.2f, 0.8f, 1.0f };
    RenderFrameData frame = board();
    gate(frame, { 4, 3, 1 }, cyan);
    // Many tiles draw one gate; one light lights for it.
    CHECK(frame.tiles.size() > 2);
    CHECK(appendEffectLights(frame, setup) == 1);
    const RenderFrameData::PointLight& light = lights(frame)[0];
    CHECK(nearPoint(light.position, { 4.5f, 3.5f, 1.5f }));
    CHECK(nearPoint(light.color, cyan));
    CHECK(near(light.intensity, setup.gateIntensity));
    CHECK(near(light.range, setup.gateRange));
    CHECK(!light.castsShadows);

    // A gate half way shut is half as bright, and an open one, which is not
    // drawn, is dark.
    RenderFrameData closing = board();
    gate(closing, { 4, 3, 1 }, cyan, 0.5f);
    CHECK(appendEffectLights(closing, setup) == 1);
    CHECK(near(lights(closing)[0].intensity, setup.gateIntensity * 0.5f, 1.0e-3f));
    RenderFrameData open = board();
    gate(open, { 4, 3, 1 }, cyan, 0.0f);
    CHECK(appendEffectLights(open, setup) == 0);

    // An enemy gate lights in its own colour, whatever colour it carries.
    RenderFrameData enemy = board();
    gate(enemy, { 4, 3, 1 }, cyan, 1.0f, true);
    CHECK(appendEffectLights(enemy, setup) == 1);
    const float strongest =
        std::max({ enemyGateColor.x, enemyGateColor.y, enemyGateColor.z });
    CHECK(nearPoint(lights(enemy)[0].color, { enemyGateColor.x / strongest,
        enemyGateColor.y / strongest, enemyGateColor.z / strongest }));
    CHECK(near(lights(enemy)[0].intensity, setup.gateIntensity, 1.0e-3f));

    // Three cells in a row are one wall and one light, at their middle, a
    // little brighter and wider than one cell's.
    RenderFrameData wall = board();
    gate(wall, { 4, 3, 1 }, cyan);
    gate(wall, { 5, 3, 1 }, cyan);
    gate(wall, { 6, 3, 1 }, cyan);
    CHECK(appendEffectLights(wall, setup) == 1);
    CHECK(nearPoint(lights(wall)[0].position, { 5.5f, 3.5f, 1.5f }));
    CHECK(near(lights(wall)[0].intensity, setup.gateIntensity * 1.5f));
    CHECK(near(lights(wall)[0].range, setup.gateRange + 0.8f));

    // Gates apart, and neighbours of different colours, keep their own.
    RenderFrameData apart = board();
    gate(apart, { 2, 3, 1 }, cyan);
    gate(apart, { 7, 3, 1 }, cyan);
    gate(apart, { 8, 3, 1 }, { 1.0f, 0.3f, 0.1f });
    CHECK(appendEffectLights(apart, setup) == 3);
}

void testTheFramesOwnLightsStayAndTheBrightestKindsFillTheRest()
{
    TEST("theFramesOwnLightsStayAndTheBrightestKindsFillTheRest");
    // A frame comes with the lights its board's decorations brought. They
    // keep their places, and the glowing things take what is left.
    RenderFrameData frame = board();
    for (std::size_t index = 0; index < 6; ++index) {
        frame.lighting.pointLights[index] = {
            .position = { static_cast<float>(index), 0.0f, 3.0f },
            .intensity = 9.0f,
            .range = 5.0f,
        };
    }
    frame.lighting.pointLightCount = 6;
    gate(frame, { 2, 2, 1 }, { 0.2f, 0.8f, 1.0f });
    gate(frame, { 9, 6, 1 }, { 0.2f, 0.8f, 1.0f });
    portal(frame, { 6, 2, 1 }, TileType::PortalSouth, { 0.6f, 0.3f, 1.0f, 1.0f });
    flame(frame, { 1.5f, 5.5f, 1.6f }, { 4.5f, 5.5f, 1.6f });
    // Room for two: the flame, then the portal. The gates go without.
    CHECK(appendEffectLights(frame, setup) == 2);
    CHECK(frame.lighting.pointLightCount == RenderFrameData::pointLightCapacity);
    for (std::size_t index = 0; index < 6; ++index) {
        CHECK(lights(frame)[index].intensity == 9.0f);
        CHECK(lights(frame)[index].castsShadows);
    }
    CHECK(nearPoint(lights(frame)[6].color, setup.flameColor));
    CHECK(nearPoint(lights(frame)[7].color, { 0.6f, 0.3f, 1.0f }));

    // A full frame takes none, and the limit holds even with room.
    frame.lighting.pointLightCount = RenderFrameData::pointLightCapacity;
    CHECK(appendEffectLights(frame, setup) == 0);
    frame.lighting.pointLightCount = 0;
    EffectLightSetup few = setup;
    few.limit = 3;
    CHECK(appendEffectLights(frame, few) == 3);
    CHECK(frame.lighting.pointLightCount == 3);
    // Flame, portal, and one of the gates: the same one every time.
    const Vec3 chosen = lights(frame)[2].position;
    CHECK(nearPoint(chosen, { 2.5f, 2.5f, 1.5f }));
    frame.lighting.pointLightCount = 0;
    CHECK(appendEffectLights(frame, few) == 3);
    CHECK(nearPoint(lights(frame)[2].position, chosen));

    // A long flame's second light waits for every other thing's first.
    RenderFrameData spare = board();
    flame(spare, { 1.5f, 5.5f, 1.6f }, { 9.5f, 5.5f, 1.6f });
    portal(spare, { 6, 2, 1 }, TileType::PortalSouth, { 0.6f, 0.3f, 1.0f, 1.0f });
    gate(spare, { 2, 2, 1 }, { 0.2f, 0.8f, 1.0f });
    CHECK(appendEffectLights(spare, few) == 3);
    CHECK(nearPoint(lights(spare)[0].color, setup.flameColor));
    CHECK(nearPoint(lights(spare)[1].color, { 0.6f, 0.3f, 1.0f }));
    CHECK(nearPoint(lights(spare)[2].color, { 0.2f, 0.8f, 1.0f }));
    spare.lighting.pointLightCount = 0;
    CHECK(appendEffectLights(spare, setup) == 4);
    CHECK(nearPoint(lights(spare)[3].color, setup.flameColor));

    // Which fires a crowded frame lights does not follow their flicker:
    // three alike with room for two, each on its own seed, and the same two
    // burn at every moment.
    EffectLightSetup two = setup;
    two.limit = 2;
    for (int step = 0; step < 60; ++step) {
        const float age = 1.0f + static_cast<float>(step) * 0.016f;
        RenderFrameData fires = board();
        flame(fires, { 2.5f, 1.5f, 1.6f }, { 4.5f, 1.5f, 1.6f }, 1.0f, age, 1.0f);
        flame(fires, { 2.5f, 3.5f, 1.6f }, { 4.5f, 3.5f, 1.6f }, 1.0f, age, 2.0f);
        flame(fires, { 2.5f, 5.5f, 1.6f }, { 4.5f, 5.5f, 1.6f }, 1.0f, age, 5.0f);
        CHECK(appendEffectLights(fires, two) == 2);
        CHECK(nearPoint(lights(fires)[0].position, { 3.5f, 1.5f, 1.6f }));
        CHECK(nearPoint(lights(fires)[1].position, { 3.5f, 3.5f, 1.6f }));
    }

    RenderFrameData crowded = board();
    for (int index = 0; index < 150; ++index) {
        flame(crowded, { static_cast<float>(index % 12) + 0.5f,
            static_cast<float>(index / 12 % 8) + 0.5f, 1.6f },
            { static_cast<float>(index % 12) + 0.5f,
                static_cast<float>(index / 12 % 8) + 0.5f, 3.6f });
    }
    CHECK(appendEffectLights(crowded, setup) == RenderFrameData::pointLightCapacity);
}

void testALightFadesOutAsItLeavesTheView()
{
    TEST("aLightFadesOutAsItLeavesTheView");
    // The camera frames the board. A gate inside it lights in full; one
    // outside it lights less the farther out it stands, and none at all
    // from its own range away, so that on a scrolling view a light is dark
    // by the time another takes its place.
    const Vec3 cyan { 0.2f, 0.8f, 1.0f };
    const auto intensityAt = [&](int x) {
        RenderFrameData frame = board();
        gate(frame, { x, 3, 1 }, cyan);
        return appendEffectLights(frame, setup) == 1 ? lights(frame)[0].intensity : 0.0f;
    };
    CHECK(near(intensityAt(11), setup.gateIntensity));
    CHECK(near(intensityAt(0), setup.gateIntensity));
    const float justOutside = intensityAt(12);
    const float furtherOut = intensityAt(13);
    CHECK(justOutside < setup.gateIntensity && justOutside > furtherOut);
    CHECK(furtherOut > 0.0f);
    CHECK(intensityAt(14) == 0.0f);
    CHECK(intensityAt(-3) == 0.0f);

    // The same when the camera frames a part of a larger board.
    RenderFrameData part = board();
    part.boardWidth = 40;
    part.boardHeight = 30;
    part.cameraExtent = RenderFrameData::CameraExtent {
        .originX = 10, .originY = 10, .width = 12, .height = 8 };
    gate(part, { 12, 12, 1 }, cyan);
    gate(part, { 30, 25, 1 }, cyan);
    CHECK(appendEffectLights(part, setup) == 1);
    CHECK(nearPoint(lights(part)[0].position, { 12.5f, 12.5f, 1.5f }));
}

} // namespace

int main()
{
    testNothingGlowsNothingLights();
    testAFlameLightsFromItsMiddle();
    testAPortalLightsFromInsideItsDoorway();
    testAGateLightsFromItsCellAndARowAsOne();
    testTheFramesOwnLightsStayAndTheBrightestKindsFillTheRest();
    testALightFadesOutAsItLeavesTheView();

    if (failures != 0) {
        std::cerr << failures << " of " << checks << " checks failed\n";
        return 1;
    }
    std::cout << "effect_lights: " << checks << " checks passed\n";
    return 0;
}
