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
    vec3 still = vec3(0.42, 0.62, 0.85);
    vec3 foam = vec3(0.92, 0.97, 1.00);
    vec3 light = pc.ambientRadiance.rgb * 0.95 + pc.sunRadiance.rgb * 0.55;
    vec4 air = inAir;
    int liquid = int(pc.part.w + 0.5);
    if (liquid == backgroundIslandLiquidLava) {
        // Molten rock, as in background_island.frag.glsl: its own light, and
        // through most of the air. What boils off its foot is smoke.
        bool smoke = kind > backgroundIslandWaterfallDrop + 0.5;
        still = smoke ? vec3(0.16, 0.10, 0.10) : vec3(0.85, 0.08, 0.008);
        foam = smoke ? vec3(0.34, 0.20, 0.17) : vec3(1.00, 0.36, 0.045);
        light = smoke ? light : vec3(2.6);
        air = smoke ? air : mix(air, vec4(0.0, 0.0, 0.0, 1.0), 0.6);
    } else if (liquid == backgroundIslandLiquidBogWater) {
        still = vec3(0.24, 0.30, 0.13);
        foam = vec3(0.60, 0.66, 0.42);
    } else if (liquid == backgroundIslandLiquidJungleWater) {
        still = vec3(0.34, 0.64, 0.60);
        foam = vec3(0.90, 0.98, 0.94);
    }
    vec3 water = mix(still, foam, white);
    // The target's alpha is the ambient-occlusion mask and is not written
    // by a blended draw; this alpha only blends.
    outColor = vec4(water * light * air.a + air.rgb, alpha);
}
