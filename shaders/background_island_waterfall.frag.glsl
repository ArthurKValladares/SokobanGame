#version 460
#extension GL_GOOGLE_include_directive : require

// One particle of a waterfall off a background island: a soft shape of
// water, lit like the island it falls from and seen through the same air.
// See background_island_waterfall.vert.glsl.

layout(location = 0) in vec2 inCorner;
layout(location = 1) in vec4 inShape;
layout(location = 2) in vec4 inAir;

layout(location = 0) out vec4 outColor;

#include "BackgroundIslandDraw.glsl"
#include "BackgroundIslandWaterfall.glsl"

float waterHash(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

// Smooth noise in [0, 1], one feature to a unit.
float waterNoise(vec2 p)
{
    vec2 cell = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(waterHash(cell), waterHash(cell + vec2(1.0, 0.0)), f.x),
        mix(waterHash(cell + vec2(0.0, 1.0)), waterHash(cell + vec2(1.0, 1.0)), f.x), f.y);
}

void main()
{
    float kind = inShape.y;
    float time = pc.air.x;
    float seed = pc.part.x * 61.0;
    // How much of the particle's opacity this point of it has, and how
    // white the water is there: 0 is still water, 1 is foam.
    float cover;
    float white;
    if (kind < backgroundIslandWaterfallSheet + 0.5) {
        // The sheet is strands of water side by side, each a little ahead
        // of or behind its neighbours. They are drawn by how long the water
        // at a point has been falling, so they lengthen as it gathers speed.
        float falling = backgroundIslandWaterfallSeconds(inShape.w);
        float strands = waterNoise(vec2(inShape.z * 9.0 + seed, (falling - time) * 1.1));
        float fine = waterNoise(vec2(inShape.z * 23.0 - seed, (falling - time * 1.25) * 2.6));
        float flow = 0.65 * strands + 0.35 * fine;
        float way = inCorner.y * 0.5 + 0.5;
        float sides = 1.0 - smoothstep(0.50, 1.0, abs(inCorner.x));
        // It breaks up toward its foot: thinner, and gone where its
        // strands are thin.
        float whole = 1.0 - smoothstep(0.45, 1.0, way);
        cover = sides * whole * mix(0.35 + 0.65 * flow, smoothstep(0.35, 0.75, flow), way);
        // Foam where it breaks over the lip, and along its fuller strands.
        white = max(0.15 + 0.80 * flow * flow, 0.9 * (1.0 - smoothstep(0.0, 0.07, way)));
    } else if (kind < backgroundIslandWaterfallStreak + 0.5) {
        float across = 1.0 - smoothstep(0.15, 1.0, abs(inCorner.x));
        cover = across * (1.0 - smoothstep(0.35, 1.0, abs(inCorner.y)));
        white = 0.60 + 0.40 * across;
    } else if (kind < backgroundIslandWaterfallDrop + 0.5) {
        cover = 1.0 - smoothstep(0.25, 1.0, length(inCorner));
        white = 1.0;
    } else {
        float thin = 1.0 - smoothstep(0.0, 1.0, length(inCorner));
        cover = thin * thin;
        white = 0.85;
    }
    float alpha = min(cover * inShape.x, 1.0);
    if (alpha <= 0.003) {
        discard;
    }
    // Lit from above by the sky and by the sun, with no side to turn away
    // from either: water in the air is bright from everywhere.
    vec3 water = mix(vec3(0.42, 0.62, 0.85), vec3(0.92, 0.97, 1.00), white);
    vec3 light = pc.ambientRadiance.rgb * 0.95 + pc.sunRadiance.rgb * 0.55;
    // The target's alpha is the ambient-occlusion mask and is not written
    // by a blended draw; this alpha only blends.
    outColor = vec4(water * light * inAir.a + inAir.rgb, alpha);
}
