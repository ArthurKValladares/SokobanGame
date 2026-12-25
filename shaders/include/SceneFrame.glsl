#ifndef SOKOBAN_SCENE_FRAME_GLSL
#define SOKOBAN_SCENE_FRAME_GLSL

// Camera and lighting for the whole frame. Mirrors SceneFrameUniform and
// PointLightUniform in VulkanRenderConstants.hpp, whose static_asserts pin the
// 14064-byte, 48-byte, and 32-byte sizes.
struct PointLightData
{
    vec4 positionAndRange;
    // rgb is linear radiance with intensity already applied. w is 1/range^2;
    // positionAndRange.w retains the range needed by cube-shadow depth.
    vec4 radianceAndInverseRangeSquared;
    vec4 shadowOptions;
};
struct RockScratchData
{
    vec4 startAndAge;
    vec4 endPatternAndDuration;
};
struct WaterContactData
{
    vec4 centerAndElevation;
    vec4 halfExtentAndRadius;
};
// The weather of the frame; WeatherUniform in WeatherLook.hpp, which works it
// out, and Weather.glsl, which reads it. All zero when there is none.
struct WeatherData
{
    mat4 worldFromClip;
    // The land, and the part of it in view: minimum and maximum corners.
    vec4 land;
    vec4 focus;
    // Where particles are: xy = the minimum corner, zw = the size.
    vec4 box;
    // The square of the ground map: xy = its corner, z = its side, w = the
    // height it was drawn down from.
    vec4 mapArea;
    // x = seconds, y = how much weather, z = how far it holds back over the
    // board.
    vec4 timeAndAmount;
    // xy = the direction it blows toward, z = how hard, w = how far a wind
    // of that strength has carried things so far.
    vec4 wind;
    // xy = the same as an offset, z = the height of the land, w = of the
    // water's surface.
    vec4 driftAndHeights;
    vec4 sunAndExposure;
    // w = whether the tonemap has a curve.
    vec4 sunLightAndCurve;
    // w = whether what no geometry covers is a flat color to leave alone.
    vec4 ambientAndFlat;
    vec4 hazeAndGroundFog;
    vec4 shaftAndAiry;
    // x = fog, y = dust, z = sheets of sand or snow, w = shafts of light.
    vec4 media;
    // x = wetness, y = ripples, z = the glow of lava, w = cloud shade.
    vec4 surfaces;
    // x = aurora, y = heat, z = rainbow, w = lightning, now.
    vec4 effects;
    vec4 tintAndSaturation;
    // xyz = where the lightning is.
    vec4 flashAndContrast;
    // w = how many lights there are.
    vec4 lightColorAndCount;
    // xy = the size of the target the air is marched into, zw = the scene's.
    vec4 targetSizes;
    vec4 lights[24];
    // A bit for each cell of the square, 64 to a row: pieces of the puzzle,
    // and water.
    uvec4 pieces[32];
    uvec4 waters[32];
};
layout(std140, set = 0, binding = 7) uniform SceneFrame
{
    mat4 clipFromWorld;
    mat4 shadowFromWorld;
    vec4 cameraPositionAndNearPlane;
    PointLightData pointLights[8];
    vec4 pointLightMeta;
    vec4 waterRipples[16];
    vec4 waterRippleMeta;
    // x = diffuse softness, y = normal detail, z = roughness floor.
    // (0, 1, 0) preserves the authored PBR response for studio frames.
    vec4 stylizedSurface;
    RockScratchData rockScratches[256];
    // x=count, y=lifetime, z=hold before fading, w=material opacity per pass.
    vec4 rockScratchMeta;
    vec4 waterRippleStyles[16];
    WaterContactData waterContacts[32];
    vec4 waterContactMeta;
    // The cloud light; see CloudLight.glsl.
    // xy slides a position along its sun ray to height zero, per unit of
    // height. z = the view's effect clock, which the clouds drift by.
    vec4 cloudLightProjection;
    // The rectangle of height zero the cloud light map covers: xy = its
    // minimum corner, zw = one over its size.
    vec4 cloudLightMapArea;
    // x = dimming on surfaces; zero when the cloud light is off. A medium's
    // own dimming arrives with that medium's draw. y = the share of a gap's
    // light the air keeps far from any cloud.
    vec4 cloudLightStrength;
    // The wind that sways grass and foliage (WindSway.glsl).
    // xy = unit direction the wind blows toward, z = the view's effect clock.
    vec4 windDirectionAndTime;
    // x = how far a tip moves in a full gust, in world units; zero is no
    // wind. y = radians of gust per world unit downwind, z = radians of
    // gust per second, w = the quick flutter's share of the sway.
    vec4 windSway;
    // The board's grid as the joints between flagstones (GroundSeams.glsl).
    // x = a crevice's width in tiles; zero draws the grid as plain lines.
    // y = how far a joint strays from its line and z = how far into a stone
    // an edge's shade reaches, both in tiles.
    vec4 groundSeamShape;
    // rgb = what the ground's colour is multiplied by in the crevice,
    // a = how much paler a stone's worn rim is.
    vec4 groundSeamTint;
    // The island's shadow on the clouds; see IslandShadow.glsl.
    // xy = the place of the grid's minimum corner, z = one over the size of
    // a node, w = how much of its light the nearest bank loses in full
    // shadow; zero when there is no shadow.
    vec4 islandShadowArea;
    // xy slides a position along its sun ray to height zero, per unit of
    // height. z = the height of the plane the shadow is drawn on. w = the
    // share of the shadow the banks and the air under the nearest take.
    vec4 islandShadowPlane;
    // The grid's nodes, a byte each, row by row.
    uvec4 islandShadowGrid[96];
    WeatherData weather;
} frame;

#endif
