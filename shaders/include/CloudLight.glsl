#ifndef SOKOBAN_CLOUD_LIGHT_GLSL
#define SOKOBAN_CLOUD_LIGHT_GLSL

// The sun, broken up by the clouds the sky draws: it gets through where the
// picture shows a way through all three banks, and is dimmed where a cloud
// stands behind. Surfaces and participating media read the same map
// (cloud_light_map.frag.glsl, which asks SkyCloudLayer.glsl as the sky
// does), and they read it at the point where the sun ray through their own
// position crosses height zero. Every point along one ray therefore gets
// one answer, which is what puts a shaft in the air exactly over the pool
// of light it ends in; and at height zero that answer is the sky's own for
// the clouds drawn behind the point, so a shaft starts beside the cloud it
// is seen next to and keeps that cloud's outline and its drift.
//
// Only the sun is dimmed. Ambient light, point lights and the shadow map are
// not this file's business.
//
// Requires SceneFrame.glsl. cloudLightLanes in SceneDrawLanes.hpp packs the
// frame lanes read here, and cloudLightCoordinate and cloudLightGap there
// are the CPU references for the functions of the same names.
layout(set = 0, binding = 18) uniform sampler2D cloudLightMap;

// Where the sun ray through a world position crosses height zero. Constant
// along that ray.
vec2 cloudLightCoordinate(vec3 worldPosition)
{
    return worldPosition.xy +
        worldPosition.z * frame.cloudLightProjection.xy;
}

// What the map holds for a place on height zero. x is the sun that gets
// there: one for open sky, zero under a cloud no light gets through. y is
// how close the place is to a cloud: one at a cloud's outline, falling to
// zero some way out into the open sky around it. The map covers the level
// and the air around it; its last sixteenth fades to an open sun far from
// any cloud, so that nothing beyond it is streaked with its edge.
vec2 cloudLightSky(vec2 coordinate)
{
    vec2 uv = (coordinate - frame.cloudLightMapArea.xy) *
        frame.cloudLightMapArea.zw;
    vec2 fromEdge = min(uv, vec2(1.0) - uv);
    float inside = clamp(min(fromEdge.x, fromEdge.y) * 16.0, 0.0, 1.0);
    vec2 held = textureLod(cloudLightMap, uv, 0.0).rg;
    return vec2(mix(1.0, held.r, inside), held.g * inside);
}

float cloudLightGap(vec2 coordinate)
{
    return cloudLightSky(coordinate).x;
}

// The share of the sun that reaches a surface: one in a gap, down to
// 1 - strength under a cloud.
float cloudLightOnSurface(vec3 worldPosition)
{
    float strength = frame.cloudLightStrength.x;
    if (strength <= 0.0) {
        return 1.0;
    }
    float gap = cloudLightGap(cloudLightCoordinate(worldPosition));
    return 1.0 - strength * (1.0 - gap);
}

// The share of the sun that reaches a point in a participating medium. Each
// medium brings its own strength, and a gain for the light that still gets
// through: the clouds take part of the sun away, and the gain gives some of
// that back inside the gaps, so the medium keeps most of its brightness and
// the shafts gain contrast. Surfaces have no gain.
//
// The air does not glow evenly inside a gap. It keeps its full light beside
// a cloud and only a share of it far out in open sky (cloudLightStrength.y),
// so what shows is a bright shaft along each cloud's edge, drawn out down-sun
// of it, instead of one even glow with holes in it. Surfaces take a gap
// whole: the board keeps broad, calm pools.
//
// A gain below one is not a gain but a mark (cloudLightGainOfASurface on the
// CPU): the medium is dense enough to be read as a surface, and takes the
// light as one does.
float cloudLightInMedium(vec3 worldPosition, float strength, float gain)
{
    if (strength <= 0.0) {
        return 1.0;
    }
    vec2 sky = cloudLightSky(cloudLightCoordinate(worldPosition));
    if (gain < 1.0) {
        return 1.0 - strength * (1.0 - sky.x);
    }
    float light = sky.x * mix(frame.cloudLightStrength.y, 1.0, sky.y);
    return (1.0 - strength * (1.0 - light)) * gain;
}

#endif
